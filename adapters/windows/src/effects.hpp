#pragma once

#include "protocol.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

namespace serum {

struct EffectOutcome {
    enum class Status { Success, Failure, Cancelled, Timeout };
    Status status = Status::Success;
    Props result;

    static EffectOutcome success(const Props& result = Props()) { return EffectOutcome{Status::Success, result}; }
    static EffectOutcome failure(const std::string& message) {
        Props p;
        p.set_str("message", message);
        return EffectOutcome{Status::Failure, p};
    }
};

const char* effect_status_name(EffectOutcome::Status status);

class EffectTask {
  public:
    virtual ~EffectTask() = default;
    virtual void cancel() = 0;
};

using EffectFinish = std::function<void(const EffectOutcome&)>;

class EffectHandler {
  public:
    virtual ~EffectHandler() = default;
    virtual std::shared_ptr<EffectTask> start(const Effect& effect, EffectFinish finish) = 0;
};

/// Host allowlist of effect types. Only registered kinds can run.
class EffectRegistry {
  public:
    void register_handler(const std::string& kind, std::shared_ptr<EffectHandler> handler);
    std::shared_ptr<EffectHandler> handler_for(const std::string& kind) const;
    bool contains(const std::string& kind) const;
    std::set<std::string> kinds() const;

  private:
    mutable std::mutex mu_;
    std::map<std::string, std::shared_ptr<EffectHandler>> handlers_;
};

/// Runs effects with exactly one terminal result per request (success,
/// failure, cancelled or timeout), per-effect timeout, scope cancellation and
/// an error for unknown effect kinds. The host never retries.
class EffectExecutor {
  public:
    EffectExecutor(std::shared_ptr<EffectRegistry> registry,
                   std::function<void(const Event&)> emit_result,
                   std::function<void(const std::string&)> emit_diagnostic);
    ~EffectExecutor();

    EffectExecutor(const EffectExecutor&) = delete;
    EffectExecutor& operator=(const EffectExecutor&) = delete;

    void submit(const Effect& effect);
    void cancel_scopes(const std::set<std::string>& alive_scopes);
    void cancel_all();
    size_t active_count() const;
    bool is_active(uint64_t request_id) const;

  private:
    struct Slot {
        Effect effect;
        bool finished = false;
        std::shared_ptr<EffectTask> task;
        uint64_t timer_gen = 0;
    };
    struct TimerEntry {
        std::chrono::steady_clock::time_point due;
        uint64_t id = 0;
        uint64_t gen = 0;
    };

    void finish(uint64_t id, const EffectOutcome& outcome);
    void timer_loop();

    mutable std::mutex mu_;
    std::map<uint64_t, Slot> slots_;
    std::set<uint64_t> completed_;
    std::shared_ptr<EffectRegistry> registry_;
    std::function<void(const Event&)> emit_result_;
    std::function<void(const std::string&)> emit_diagnostic_;

    std::mutex timer_mu_;
    std::condition_variable timer_cv_;
    std::vector<TimerEntry> timers_;
    bool stop_ = false;
    uint64_t next_gen_ = 1;
    std::thread timer_thread_;
};

}  // namespace serum
