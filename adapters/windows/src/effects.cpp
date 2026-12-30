#include "effects.hpp"

#include <algorithm>
#include <stdexcept>

namespace serum {

const char* effect_status_name(EffectOutcome::Status status) {
    switch (status) {
        case EffectOutcome::Status::Success: return "success";
        case EffectOutcome::Status::Failure: return "failure";
        case EffectOutcome::Status::Cancelled: return "cancelled";
        case EffectOutcome::Status::Timeout: return "timeout";
    }
    return "failure";
}

void EffectRegistry::register_handler(const std::string& kind, std::shared_ptr<EffectHandler> handler) {
    std::lock_guard<std::mutex> lock(mu_);
    if (handlers_.count(kind)) throw std::invalid_argument("Effect handler '" + kind + "' is already registered.");
    handlers_[kind] = std::move(handler);
}

std::shared_ptr<EffectHandler> EffectRegistry::handler_for(const std::string& kind) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = handlers_.find(kind);
    return it == handlers_.end() ? nullptr : it->second;
}

bool EffectRegistry::contains(const std::string& kind) const {
    return handler_for(kind) != nullptr;
}

std::set<std::string> EffectRegistry::kinds() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::set<std::string> out;
    for (const auto& kv : handlers_) out.insert(kv.first);
    return out;
}

EffectExecutor::EffectExecutor(std::shared_ptr<EffectRegistry> registry,
                               std::function<void(const Event&)> emit_result,
                               std::function<void(const std::string&)> emit_diagnostic)
    : registry_(std::move(registry)),
      emit_result_(std::move(emit_result)),
      emit_diagnostic_(std::move(emit_diagnostic)) {
    timer_thread_ = std::thread([this] { timer_loop(); });
}

EffectExecutor::~EffectExecutor() {
    cancel_all();
    {
        std::lock_guard<std::mutex> lock(timer_mu_);
        stop_ = true;
    }
    timer_cv_.notify_all();
    if (timer_thread_.joinable()) timer_thread_.join();
}

void EffectExecutor::submit(const Effect& effect) {
    bool duplicate = false;
    bool unsupported = false;
    std::shared_ptr<EffectHandler> handler;
    uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (slots_.count(effect.request_id) || completed_.count(effect.request_id)) {
            duplicate = true;
        } else {
            handler = registry_->handler_for(effect.kind);
            if (!handler) {
                unsupported = true;
                completed_.insert(effect.request_id);
            } else {
                gen = next_gen_++;
                Slot slot;
                slot.effect = effect;
                slot.timer_gen = gen;
                slots_[effect.request_id] = slot;
            }
        }
    }
    if (duplicate) {
        emit_diagnostic_("Duplicate effect request_id " + std::to_string(effect.request_id) + " ignored for '" + effect.kind + "'.");
        return;
    }
    if (unsupported || !handler) {
        emit_diagnostic_("Unsupported effect '" + effect.kind + "' is not in the host allowlist for platform windows.");
        Props result;
        result.set_str("message", "Unsupported effect '" + effect.kind + "' on windows.");
        emit_result_(Event::effect_result(effect.request_id, "failure", result));
        return;
    }
    {
        std::lock_guard<std::mutex> lock(timer_mu_);
        timers_.push_back(TimerEntry{
            std::chrono::steady_clock::now() + std::chrono::milliseconds(effect.timeout_ms),
            effect.request_id,
            gen,
        });
    }
    timer_cv_.notify_one();

    uint64_t id = effect.request_id;
    std::shared_ptr<EffectTask> task = handler->start(effect, [this, id](const EffectOutcome& outcome) {
        finish(id, outcome);
    });

    bool cancel_now = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = slots_.find(id);
        if (it != slots_.end() && !it->second.finished && it->second.timer_gen == gen) {
            it->second.task = task;
        } else {
            cancel_now = true;
        }
    }
    if (cancel_now && task) task->cancel();
}

void EffectExecutor::finish(uint64_t id, const EffectOutcome& outcome) {
    Effect effect;
    std::shared_ptr<EffectTask> task;
    {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = slots_.find(id);
        if (it == slots_.end() || it->second.finished) return;
        it->second.finished = true;
        effect = it->second.effect;
        task = it->second.task;
        slots_.erase(it);
        completed_.insert(id);
    }
    // Marked finished under the lock before cancelling, so an outcome reported
    // from the cancel path is ignored.
    if (task) task->cancel();
    emit_result_(Event::effect_result(effect.request_id, effect_status_name(outcome.status), outcome.result));
}

void EffectExecutor::cancel_scopes(const std::set<std::string>& alive_scopes) {
    std::vector<uint64_t> ids;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto& kv : slots_) {
            if (!alive_scopes.count(kv.second.effect.scope)) ids.push_back(kv.first);
        }
    }
    for (uint64_t id : ids) finish(id, EffectOutcome{EffectOutcome::Status::Cancelled, Props()});
}

void EffectExecutor::cancel_all() {
    std::vector<uint64_t> ids;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto& kv : slots_) ids.push_back(kv.first);
    }
    for (uint64_t id : ids) finish(id, EffectOutcome{EffectOutcome::Status::Cancelled, Props()});
}

size_t EffectExecutor::active_count() const {
    std::lock_guard<std::mutex> lock(mu_);
    return slots_.size();
}

bool EffectExecutor::is_active(uint64_t request_id) const {
    std::lock_guard<std::mutex> lock(mu_);
    return slots_.count(request_id) > 0;
}

void EffectExecutor::timer_loop() {
    std::unique_lock<std::mutex> lock(timer_mu_);
    while (!stop_) {
        if (timers_.empty()) {
            timer_cv_.wait(lock);
            continue;
        }
        auto earliest = std::min_element(timers_.begin(), timers_.end(), [](const TimerEntry& a, const TimerEntry& b) {
            return a.due < b.due;
        });
        auto due = earliest->due;
        timer_cv_.wait_until(lock, due);
        if (stop_) break;
        auto now = std::chrono::steady_clock::now();
        std::vector<TimerEntry> due_entries;
        for (auto it = timers_.begin(); it != timers_.end();) {
            if (it->due <= now) {
                due_entries.push_back(*it);
                it = timers_.erase(it);
            } else {
                ++it;
            }
        }
        lock.unlock();
        for (const auto& t : due_entries) {
            bool fire = false;
            {
                std::lock_guard<std::mutex> mlock(mu_);
                auto it = slots_.find(t.id);
                if (it != slots_.end() && !it->second.finished && it->second.timer_gen == t.gen) fire = true;
            }
            if (fire) finish(t.id, EffectOutcome{EffectOutcome::Status::Timeout, Props()});
        }
        lock.lock();
    }
}

}  // namespace serum
