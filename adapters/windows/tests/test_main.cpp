// Portable Serum adapter tests. Runs on macOS and Windows with any C++17
// compiler; links the Blood-built Serum library (build/macos/libserum.a on
// macOS, serum.lib on Windows).
#include "codec.hpp"
#include "conformance.hpp"
#include "effects.hpp"
#include "field_sync.hpp"
#include "mini_json.hpp"
#include "protocol.hpp"
#include "recovery.hpp"
#include "reconciler.hpp"
#include "session.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace serum;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(cond)) {                                                                   \
            ++g_failures;                                                                \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n";   \
        }                                                                                \
    } while (0)

#define CHECK_EQ(a, b)                                                                   \
    do {                                                                                 \
        ++g_checks;                                                                      \
        auto _va = (a);                                                                  \
        auto _vb = (b);                                                                  \
        if (!(_va == _vb)) {                                                             \
            ++g_failures;                                                                \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " #a " != " #b "\n"; \
        }                                                                                \
    } while (0)

template <typename F>
static bool throws_core_error(F&& fn, CoreError::Kind kind, std::string* message = nullptr) {
    try {
        fn();
    } catch (const CoreError& e) {
        if (message) *message = e.what();
        return e.kind() == kind;
    } catch (...) {
        return false;
    }
    return false;
}

template <typename F>
static bool throws_decode_error(F&& fn) {
    try {
        fn();
    } catch (const DecodeError&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

static std::string read_text(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static Bytes read_bytes(const std::string& path) {
    std::string s = read_text(path);
    return Bytes(s.begin(), s.end());
}

static Node* find_mut(Node& n, const std::string& id) {
    if (n.id == id) return &n;
    for (auto& c : n.children) {
        if (Node* hit = find_mut(c, id)) return hit;
    }
    return nullptr;
}

static const std::set<std::string> kViews = {"reference.status"};
static const std::set<std::string> kEffects = {"reference.attention"};

// ---------------------------------------------------------------------------

static void test_manifest_and_startup_checks() {
    Manifest m = CoreSession::fetch_manifest();
    CHECK_EQ(m.name, std::string("Serum Reference"));
    CHECK_EQ(m.protocol_version, uint64_t(1));
    CHECK_EQ(m.snapshot_version, uint64_t(2));
    CHECK(m.custom_views == std::vector<std::string>{"reference.status"});
    CHECK(m.custom_effects == std::vector<std::string>{"reference.attention"});
    CHECK_EQ(m.builtin_effects.size(), size_t(7));

    std::string msg;
    bool missing_view = throws_core_error(
        [&] { CoreSession s(HostInfo(), std::nullopt, std::set<std::string>{}); },
        CoreError::Kind::MissingCustomView, &msg);
    CHECK(missing_view);
    CHECK(msg.find("reference.status") != std::string::npos);
    CHECK(msg.find("windows") != std::string::npos);

    msg.clear();
    bool missing_effect = throws_core_error(
        [&] { CoreSession s(HostInfo(), std::nullopt, kViews, std::set<std::string>{}); },
        CoreError::Kind::MissingCustomEffect, &msg);
    CHECK(missing_effect);
    CHECK(msg.find("reference.attention") != std::string::npos);
    CHECK(msg.find("windows") != std::string::npos);
}

static void test_conformance(const std::string& root) {
    ConformanceSummary sum = run_conformance_dir(root + "/conformance/scenarios", root + "/conformance/golden");
    for (const auto& f : sum.failures) std::cerr << "CONFORMANCE FAIL " << f << "\n";
    std::cout << "conformance scenarios=" << sum.scenarios << " steps=" << sum.steps << " checks=" << sum.checks
              << " failures=" << sum.failures.size() << "\n";
    CHECK(sum.failures.empty());
    CHECK_EQ(sum.scenarios, size_t(8));
    CHECK(sum.steps >= 58);
    CHECK(sum.checks >= 170);
}

static void test_golden_tamper_and_validation(const std::string& root) {
    const std::string golden = root + "/conformance/golden/";
    Bytes bytes = read_bytes(golden + "form_edit.0.bin");
    Frame frame = decode_frame(bytes);
    CHECK(decode_frame(bytes) == frame);

    Bytes bad_version = bytes;
    bad_version[0] = 99;
    CHECK(throws_decode_error([&] { decode_frame(bad_version); }));

    for (size_t cut : {size_t(0), size_t(1), size_t(5), bytes.size() / 2, bytes.size() - 1}) {
        Bytes prefix(bytes.begin(), bytes.begin() + static_cast<long>(cut));
        CHECK(throws_decode_error([&] { decode_frame(prefix); }));
    }
    Bytes trailing = bytes;
    trailing.push_back(0);
    CHECK(throws_decode_error([&] { decode_frame(trailing); }));

    std::mt19937 rng(12345);
    for (int i = 0; i < 500; ++i) {
        Bytes junk(static_cast<size_t>(rng() % 65));
        for (auto& b : junk) b = static_cast<uint8_t>(rng() & 0xFF);
        CHECK(throws_decode_error([&] { decode_frame(junk); }));
    }

    // Mutating a decoded frame: secret text prop is rejected.
    Frame f1 = frame;
    Node* secure = find_mut(f1.root, "f.token");
    CHECK(secure != nullptr);
    if (secure) {
        secure->props.set_str("text", "secret");
        std::string msg;
        bool threw = false;
        try {
            validate_frame(f1);
        } catch (const DecodeError& e) {
            threw = true;
            msg = e.what();
        }
        CHECK(threw);
        CHECK(msg.find("secret") != std::string::npos);
    }

    // Raw style property is rejected.
    Frame f2 = frame;
    Node* heading = find_mut(f2.root, "form.heading");
    CHECK(heading != nullptr);
    if (heading) {
        heading->props.set_str("color", "#fff");
        CHECK(throws_decode_error([&] { validate_frame(f2); }));
    }

    // Duplicate node id is rejected.
    Frame f3 = frame;
    Node* label = find_mut(f3.root, "form.sync_label");
    Node* status = find_mut(f3.root, "form.status");
    CHECK(label != nullptr && status != nullptr);
    if (label && status) {
        label->id = status->id;
        CHECK(throws_decode_error([&] { validate_frame(f3); }));
    }

    // Missing accessible name is rejected.
    Frame f4 = frame;
    Node* save = find_mut(f4.root, "b.save");
    CHECK(save != nullptr);
    if (save) {
        save->props.set_str("label", "   ");
        CHECK(throws_decode_error([&] { validate_frame(f4); }));
    }
}

static void test_trap_detection_and_restore() {
    CoreSession session(HostInfo(), std::nullopt, kViews, kEffects);
    Props p;
    p.set_u64("revision", 1);
    p.set_str("text", "Ada");
    Frame f1 = session.dispatch(Event::change("f.name", p));
    CHECK_EQ(f1.find("f.name")->props.str("text").value_or(""), std::string("Ada"));
    Props toggle;
    toggle.set_bool("checked", true);
    session.dispatch(Event::change("f.notify", toggle));
    Bytes snap = session.snapshot();

    std::string trap_msg;
    int32_t trap_code = 0;
    try {
        session.dispatch(Event::debug_trap());
        CHECK(false);
    } catch (const CoreError& e) {
        CHECK(e.kind() == CoreError::Kind::Trap);
        trap_code = e.trap_code();
        trap_msg = e.what();
    }
    CHECK(trap_code != 0);
    CHECK(trap_msg.find("trap") != std::string::npos);
    session.destroy();
    CHECK(!session.is_open());

    CoreSession restored(HostInfo(), std::optional<Bytes>(snap), kViews, kEffects);
    Frame f2 = restored.dispatch(Event::lifecycle("resume"));
    CHECK_EQ(f2.find("f.name")->props.str("text").value_or(""), std::string("Ada"));
    CHECK_EQ(f2.find("f.name")->props.u64("revision").value_or(0), uint64_t(1));
    CHECK_EQ(f2.find("f.notify")->props.bool_value("checked").value_or(false), true);

    // Trap again on restore: policy starts clean and keeps the bad snapshot.
    RecoveryPolicy policy;
    policy.note_healthy(snap);
    CHECK(policy.note_trap() == RecoveryPlan::restore(snap));
    CHECK(throws_core_error([&] { restored.dispatch(Event::debug_trap()); }, CoreError::Kind::Trap));
    CHECK(policy.note_trap() == RecoveryPlan::start_clean(snap));
    CHECK(policy.bad_snapshot().has_value());
    restored.destroy();

    CoreSession clean(HostInfo(), std::nullopt, kViews, kEffects);
    Frame f3 = clean.dispatch(Event::lifecycle("resume"));
    CHECK_EQ(f3.find("f.name")->props.str("text").value_or("x"), std::string(""));
}

static Bytes make_snapshot(uint16_t version, const Props& payload) {
    Bytes out = {'S', 'R', 'S', 'N', 'A', 'P', static_cast<uint8_t>(version & 0xFF), static_cast<uint8_t>(version >> 8)};
    Bytes p = encode_props(payload);
    out.insert(out.end(), p.begin(), p.end());
    return out;
}

static void test_snapshot_migration_invalid_future_roundtrip() {
    // v1 migration: only name + notify existed.
    Props v1p;
    v1p.set_str("name", "Legacy");
    v1p.set_bool("notify", true);
    Bytes v1 = make_snapshot(1, v1p);
    {
        CoreSession s(HostInfo(), std::optional<Bytes>(v1), kViews, kEffects);
        Frame f = s.dispatch(Event::lifecycle("resume"));
        CHECK_EQ(f.find("f.name")->props.str("text").value_or(""), std::string("Legacy"));
        CHECK_EQ(f.find("f.name")->props.u64("revision").value_or(99), uint64_t(0));
        CHECK_EQ(f.find("f.notify")->props.bool_value("checked").value_or(false), true);
        CHECK_EQ(f.find("f.theme")->props.str("selected").value_or(""), std::string("system"));
        CHECK(f.find("nav")->props.strs("path").value_or(std::vector<std::string>{}) == std::vector<std::string>{"form"});
    }
    // Invalid snapshot starts clean.
    {
        Bytes junk = {1, 2, 3, 4, 5};
        CoreSession s(HostInfo(), std::optional<Bytes>(junk), kViews, kEffects);
        Frame f = s.dispatch(Event::lifecycle("resume"));
        CHECK_EQ(f.find("f.name")->props.str("text").value_or("x"), std::string(""));
    }
    // Future schema version starts clean.
    {
        Props fp;
        fp.set_str("name", "Future");
        fp.set_bool("notify", true);
        Bytes future = make_snapshot(99, fp);
        CoreSession s(HostInfo(), std::optional<Bytes>(future), kViews, kEffects);
        Frame f = s.dispatch(Event::lifecycle("resume"));
        CHECK_EQ(f.find("f.name")->props.str("text").value_or("x"), std::string(""));
    }
    // v2 round trip keeps form fields, theme, rows window.
    {
        CoreSession s(HostInfo(), std::nullopt, kViews, kEffects);
        Props p;
        p.set_u64("revision", 3);
        p.set_str("text", "Ada");
        s.dispatch(Event::change("f.name", p));
        Props t;
        t.set_bool("checked", true);
        s.dispatch(Event::change("f.notify", t));
        s.dispatch(Event::select("f.theme", "dark"));
        s.dispatch(Event::select("nav", "rows"));
        s.dispatch(Event::range("rows.list", 200, 15));
        Bytes snap = s.snapshot();
        CHECK(snap.size() > 8);
        CHECK(std::string(snap.begin(), snap.begin() + 6) == "SRSNAP");
        CHECK_EQ(int(snap[6]), 2);
        CHECK_EQ(int(snap[7]), 0);
        s.destroy();

        CoreSession r(HostInfo(), std::optional<Bytes>(snap), kViews, kEffects);
        Frame f1 = r.dispatch(Event::lifecycle("resume"));
        CHECK_EQ(f1.find("rows.list")->props.u64("count").value_or(0), uint64_t(10000));
        CHECK_EQ(f1.find("rows.list")->props.u64("first").value_or(0), uint64_t(190));
        CHECK_EQ(f1.find("rows.list")->props.table("rows").value_or(std::vector<Props>{}).size(), size_t(35));
        r.dispatch(Event::select("nav", "form"));
        Frame f2 = r.dispatch(Event::focus("f.name"));
        CHECK_EQ(f2.find("f.name")->props.str("text").value_or(""), std::string("Ada"));
        CHECK_EQ(f2.find("f.name")->props.u64("revision").value_or(0), uint64_t(3));
        CHECK_EQ(f2.find("f.notify")->props.bool_value("checked").value_or(false), true);
        CHECK_EQ(f2.find("f.theme")->props.str("selected").value_or(""), std::string("dark"));
    }
}

static void test_secret_redaction() {
    const std::string secret = "cpp-secret-token";
    CoreSession s(HostInfo(), std::nullopt, kViews, kEffects);
    Props p;
    p.set_u64("revision", 1);
    p.set_str("text", secret);
    s.dispatch(Event::change("f.token", p));
    Frame f1 = s.dispatch(Event::focus("f.name"));
    CHECK(!f1.find("f.token")->props.has("text"));
    CHECK_EQ(f1.find("f.token")->props.u64("revision").value_or(0), uint64_t(1));
    CHECK(json_dump(f1).find(secret) == std::string::npos);
    CHECK(s.inspect().find(secret) == std::string::npos);
    CHECK(s.inspect().find("root") != std::string::npos);
    Bytes snap1 = s.snapshot();
    CHECK(std::string(snap1.begin(), snap1.end()).find(secret) == std::string::npos);

    Frame f2 = s.dispatch(Event::press("b.save"));
    CHECK_EQ(f2.effects.size(), size_t(2));
    CHECK_EQ(f2.effects[0].kind, std::string("storage.set"));
    CHECK_EQ(f2.effects[1].kind, std::string("secret.set"));
    CHECK_EQ(f2.effects[1].payload.str("key").value_or(""), std::string("api_token"));
    CHECK_EQ(f2.effects[1].payload.str("value").value_or(""), secret);
    std::string dump2 = json_dump(f2);
    CHECK(dump2.find(secret) == std::string::npos);
    CHECK(dump2.find("<redacted>") != std::string::npos);
    Bytes snap2 = s.snapshot();
    CHECK(std::string(snap2.begin(), snap2.end()).find(secret) == std::string::npos);

    Frame f3 = s.dispatch(Event::focus("f.name"));
    CHECK_EQ(f3.find("f.token")->props.u64("revision").value_or(0), uint64_t(2));
    CHECK(f3.find("form.token_note") == nullptr);
    CHECK(json_dump(f3).find(secret) == std::string::npos);
}

static void test_multithread_serialization() {
    constexpr int worker_count = 8;
    constexpr int dispatches_per_worker = 1250;
    constexpr int dispatch_count = worker_count * dispatches_per_worker;
    const std::string name = "คุณน้ำ 日本語 👩🏽‍💻";
    CoreSession s(HostInfo(), std::nullopt, kViews, kEffects);
    Props p;
    p.set_u64("revision", 1);
    p.set_str("text", name);
    s.dispatch(Event::change("f.name", p));

    std::mutex mu;
    std::vector<uint64_t> sequences;
    std::vector<std::string> errors;
    std::vector<std::thread> threads;
    for (int t = 0; t < worker_count; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < dispatches_per_worker; ++i) {
                try {
                    Frame f = s.dispatch(Event::focus("f.name"));
                    std::lock_guard<std::mutex> lock(mu);
                    sequences.push_back(f.sequence);
                } catch (const std::exception& e) {
                    std::lock_guard<std::mutex> lock(mu);
                    errors.push_back(e.what());
                    break;
                }
            }
        });
    }
    for (auto& th : threads) th.join();
    CHECK(errors.empty());
    CHECK_EQ(sequences.size(), size_t(dispatch_count));
    std::set<uint64_t> unique(sequences.begin(), sequences.end());
    CHECK_EQ(unique.size(), size_t(dispatch_count));
    CHECK(!unique.empty() && *unique.begin() == 2 && *unique.rbegin() == dispatch_count + 1);
    Frame fin = s.dispatch(Event::lifecycle("resume"));
    const Node* field = fin.find("f.name");
    CHECK(field != nullptr);
    if (field) {
        CHECK_EQ(field->props.str("text").value_or(""), name);
        CHECK_EQ(field->props.u64("revision").value_or(0), uint64_t(1));
    }
}

// ---------------------------------------------------------------------------

static void test_field_sync() {
    {
        FieldSyncModel m;
        auto c1 = m.local_edit("A");
        CHECK(c1.has_value());
        CHECK(*c1 == (TextChange{"A", 1}));
        auto c2 = m.local_edit("Ad");
        CHECK(c2.has_value());
        CHECK(*c2 == (TextChange{"Ad", 2}));
        CHECK(!m.local_edit("Ad").has_value());
    }
    {
        FieldSyncModel m;
        m.local_edit("Ada");
        CHECK(m.apply_core_text("Ada", 1) == CoreTextApply::Ignored);
        CHECK_EQ(m.text(), std::string("Ada"));
        CHECK(m.apply_core_text("Old", 0) == CoreTextApply::Ignored);
        CHECK_EQ(m.text(), std::string("Ada"));
    }
    {
        FieldSyncModel m("Ada", 1);
        CHECK(m.apply_core_text("", 2) == CoreTextApply::Applied);
        CHECK_EQ(m.text(), std::string(""));
        CHECK_EQ(m.revision(), uint64_t(2));
        auto c = m.local_edit("Echo");
        CHECK(c.has_value());
        CHECK(*c == (TextChange{"Echo", 3}));
    }
    {
        FieldSyncModel m("Ada", 1);
        CHECK(m.apply_core_text("Ada", 2) == CoreTextApply::Applied);
        m.begin_composition();
        CHECK(!m.local_edit("ก").has_value());
        CHECK(!m.local_edit("กำ").has_value());
        CHECK(!m.local_edit("กำ😀").has_value());
        CHECK_EQ(m.text(), std::string("กำ😀"));
        CHECK_EQ(m.revision(), uint64_t(2));
        CHECK(m.apply_core_text("Reset", 3) == CoreTextApply::Deferred);
        CHECK_EQ(m.text(), std::string("กำ😀"));
        CompositionEnd end = m.end_composition(std::string("กำ😀"));
        CHECK(end.has_change);
        CHECK(!end.has_adopt);
        CHECK(end.change == (TextChange{"กำ😀", 4}));
        CHECK(!m.composing());
    }
    {
        FieldSyncModel m("Ada", 1);
        m.begin_composition();
        m.local_edit("あ");
        CHECK(m.apply_core_text("", 2) == CoreTextApply::Deferred);
        CompositionEnd end = m.end_composition(std::nullopt);
        CHECK(end.has_adopt);
        CHECK_EQ(end.adopt_text, std::string(""));
        CHECK_EQ(m.text(), std::string(""));
        CHECK_EQ(m.revision(), uint64_t(2));
        CHECK(!m.composing());
    }
    {
        FieldSyncModel m("Ada", 1);
        m.begin_composition();
        m.local_edit("Ada");
        CompositionEnd end = m.end_composition(std::string("Ada"));
        CHECK(!end.has_change);
        CHECK(!end.has_adopt);
        CHECK_EQ(m.revision(), uint64_t(1));
    }
    {
        FieldSyncModel m;
        for (const std::string& sample : {std::string("สวัสดี"), std::string("こんにちは"), std::string("你好"), std::string("😀🎉")}) {
            auto c = m.local_edit(sample);
            CHECK(c.has_value());
            CHECK_EQ(c->text, sample);
            CHECK(m.apply_core_text(sample, m.revision()) == CoreTextApply::Ignored);
        }
    }
}

struct EventLog {
    std::mutex mu;
    std::vector<Event> events;
    std::vector<std::string> diagnostics;

    void result(const Event& e) {
        std::lock_guard<std::mutex> lock(mu);
        events.push_back(e);
    }
    void diag(const std::string& m) {
        std::lock_guard<std::mutex> lock(mu);
        diagnostics.push_back(m);
    }
    std::vector<std::string> descriptions() {
        std::lock_guard<std::mutex> lock(mu);
        std::vector<std::string> out;
        for (const auto& e : events) {
            out.push_back(std::to_string(e.payload.u64("request_id").value_or(0)) + ":" + e.payload.str("status").value_or("?"));
        }
        return out;
    }
    size_t event_count() {
        std::lock_guard<std::mutex> lock(mu);
        return events.size();
    }
    std::vector<std::string> diags() {
        std::lock_guard<std::mutex> lock(mu);
        return diagnostics;
    }
};

class ControlledTask : public EffectTask {
  public:
    void cancel() override { cancelled_.fetch_add(1); }
    int cancelled() const { return cancelled_.load(); }

  private:
    std::atomic<int> cancelled_{0};
};

class ControlledHandler : public EffectHandler {
  public:
    std::shared_ptr<EffectTask> start(const Effect& effect, EffectFinish finish) override {
        auto task = std::make_shared<ControlledTask>();
        std::lock_guard<std::mutex> lock(mu_);
        starts_.push_back({effect, finish});
        tasks_.push_back(task);
        return task;
    }
    size_t start_count() const {
        std::lock_guard<std::mutex> lock(mu_);
        return starts_.size();
    }
    EffectFinish finish_at(size_t i) const {
        std::lock_guard<std::mutex> lock(mu_);
        return starts_.at(i).second;
    }
    std::shared_ptr<ControlledTask> task_at(size_t i) const {
        std::lock_guard<std::mutex> lock(mu_);
        return tasks_.at(i);
    }

  private:
    mutable std::mutex mu_;
    std::vector<std::pair<Effect, EffectFinish>> starts_;
    std::vector<std::shared_ptr<ControlledTask>> tasks_;
};

class ImmediateSuccessHandler : public EffectHandler {
  public:
    std::shared_ptr<EffectTask> start(const Effect&, EffectFinish finish) override {
        finish(EffectOutcome::success());
        return nullptr;
    }
};

static Effect make_effect(uint64_t id, const std::string& kind, uint64_t timeout_ms, const std::string& scope) {
    Effect e;
    e.request_id = id;
    e.kind = kind;
    e.timeout_ms = timeout_ms;
    e.scope = scope;
    return e;
}

template <typename Predicate>
static bool wait_until(Predicate pred, int timeout_ms = 2000) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return pred();
}

static std::string join(const std::vector<std::string>& xs) {
    std::string out;
    for (const auto& x : xs) out += x + ",";
    return out;
}

static void test_effects() {
    {
        auto registry = std::make_shared<EffectRegistry>();
        auto handler = std::make_shared<ControlledHandler>();
        registry->register_handler("http.request", handler);
        EventLog log;
        {
            EffectExecutor exec(registry, [&](const Event& e) { log.result(e); }, [&](const std::string& m) { log.diag(m); });
            exec.submit(make_effect(7, "http.request", 5000, "screen.network"));
            CHECK_EQ(handler->start_count(), size_t(1));
            CHECK_EQ(exec.active_count(), size_t(1));
            EffectFinish finish = handler->finish_at(0);
            finish(EffectOutcome::success());
            finish(EffectOutcome::failure("late"));
            finish(EffectOutcome::success());
            CHECK(join(log.descriptions()) == "7:success,");
            CHECK_EQ(exec.active_count(), size_t(0));
            CHECK_EQ(handler->task_at(0)->cancelled(), 1);
        }
    }
    {
        auto registry = std::make_shared<EffectRegistry>();
        auto handler = std::make_shared<ControlledHandler>();
        registry->register_handler("http.request", handler);
        EventLog log;
        {
            EffectExecutor exec(registry, [&](const Event& e) { log.result(e); }, [&](const std::string& m) { log.diag(m); });
            exec.submit(make_effect(3, "http.request", 40, "screen.network"));
            CHECK(wait_until([&] { return log.event_count() == 1; }));
            CHECK(join(log.descriptions()) == "3:timeout,");
            handler->finish_at(0)(EffectOutcome::success());
            CHECK(join(log.descriptions()) == "3:timeout,");
            CHECK_EQ(exec.active_count(), size_t(0));
            CHECK(handler->task_at(0)->cancelled() >= 1);
        }
    }
    {
        auto registry = std::make_shared<EffectRegistry>();
        auto handler = std::make_shared<ControlledHandler>();
        registry->register_handler("http.request", handler);
        registry->register_handler("reference.attention", handler);
        EventLog log;
        {
            EffectExecutor exec(registry, [&](const Event& e) { log.result(e); }, [&](const std::string& m) { log.diag(m); });
            exec.submit(make_effect(1, "http.request", 5000, "screen.network"));
            exec.submit(make_effect(2, "reference.attention", 5000, "app"));
            CHECK_EQ(exec.active_count(), size_t(2));
            exec.cancel_scopes({"app"});
            CHECK(join(log.descriptions()) == "1:cancelled,");
            CHECK_EQ(exec.active_count(), size_t(1));
            handler->finish_at(0)(EffectOutcome::success());
            CHECK(join(log.descriptions()) == "1:cancelled,");
            handler->finish_at(1)(EffectOutcome::success());
            CHECK(join(log.descriptions()) == "1:cancelled,2:success,");
            CHECK_EQ(exec.active_count(), size_t(0));
        }
    }
    {
        auto registry = std::make_shared<EffectRegistry>();
        auto handler = std::make_shared<ControlledHandler>();
        registry->register_handler("http.request", handler);
        EventLog log;
        {
            EffectExecutor exec(registry, [&](const Event& e) { log.result(e); }, [&](const std::string& m) { log.diag(m); });
            exec.submit(make_effect(1, "http.request", 5000, "app"));
            exec.cancel_all();
            CHECK(join(log.descriptions()) == "1:cancelled,");
            handler->finish_at(0)(EffectOutcome::success());
            CHECK(join(log.descriptions()) == "1:cancelled,");
        }
    }
    {
        auto registry = std::make_shared<EffectRegistry>();
        EventLog log;
        {
            EffectExecutor exec(registry, [&](const Event& e) { log.result(e); }, [&](const std::string& m) { log.diag(m); });
            exec.submit(make_effect(9, "evil.effect", 1000, "app"));
            CHECK(join(log.descriptions()) == "9:failure,");
            CHECK_EQ(log.diags().size(), size_t(1));
            CHECK(log.diags()[0].find("evil.effect") != std::string::npos);
            CHECK(log.diags()[0].find("windows") != std::string::npos);
            CHECK_EQ(exec.active_count(), size_t(0));
        }
    }
    {
        auto registry = std::make_shared<EffectRegistry>();
        auto handler = std::make_shared<ControlledHandler>();
        registry->register_handler("http.request", handler);
        EventLog log;
        {
            EffectExecutor exec(registry, [&](const Event& e) { log.result(e); }, [&](const std::string& m) { log.diag(m); });
            Effect e = make_effect(5, "http.request", 5000, "app");
            exec.submit(e);
            exec.submit(e);
            CHECK_EQ(handler->start_count(), size_t(1));
            CHECK_EQ(log.diags().size(), size_t(1));
            handler->finish_at(0)(EffectOutcome::success());
            CHECK(join(log.descriptions()) == "5:success,");
            exec.submit(e);
            CHECK_EQ(handler->start_count(), size_t(1));
            CHECK_EQ(log.event_count(), size_t(1));
        }
    }
    {
        auto registry = std::make_shared<EffectRegistry>();
        registry->register_handler("reference.attention", std::make_shared<ImmediateSuccessHandler>());
        EventLog log;
        {
            EffectExecutor exec(registry, [&](const Event& e) { log.result(e); }, [&](const std::string& m) { log.diag(m); });
            exec.submit(make_effect(11, "reference.attention", 5000, "app"));
            CHECK(join(log.descriptions()) == "11:success,");
            CHECK(!exec.is_active(11));
        }
        bool threw = false;
        try {
            registry->register_handler("reference.attention", std::make_shared<ImmediateSuccessHandler>());
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        CHECK(threw);
        CHECK(registry->contains("reference.attention"));
        CHECK(!registry->contains("other"));
    }
}

static void test_recovery_policy() {
    {
        RecoveryPolicy p;
        p.note_healthy(Bytes{1, 2, 3});
        CHECK(p.note_trap() == RecoveryPlan::restore(Bytes{1, 2, 3}));
        CHECK_EQ(p.traps_seen(), 1);
        CHECK(!p.bad_snapshot().has_value());
    }
    {
        RecoveryPolicy p;
        p.note_healthy(Bytes{9, 9});
        CHECK(p.note_trap() == RecoveryPlan::restore(Bytes{9, 9}));
        CHECK(p.note_trap() == RecoveryPlan::start_clean(Bytes{9, 9}));
        CHECK(p.bad_snapshot() == std::optional<Bytes>(Bytes{9, 9}));
        CHECK(!p.last_good_snapshot().has_value());
    }
    {
        RecoveryPolicy p;
        p.note_healthy(Bytes{1});
        CHECK(p.note_trap() == RecoveryPlan::restore(Bytes{1}));
        p.note_healthy(Bytes{2});
        CHECK(p.note_trap() == RecoveryPlan::restore(Bytes{2}));
        CHECK_EQ(p.traps_seen(), 2);
    }
    {
        RecoveryPolicy p;
        CHECK(p.note_trap() == RecoveryPlan::restore(std::nullopt));
    }
    {
        RecoveryPolicy p;
        p.note_healthy(Bytes{4, 5});
        p.note_trap();
        CHECK(p.note_restore_failed() == RecoveryPlan::start_clean(Bytes{4, 5}));
        CHECK(p.bad_snapshot() == std::optional<Bytes>(Bytes{4, 5}));
    }
}

static Node text_node(const std::string& id, const std::string& text = "t") {
    Node n;
    n.id = id;
    n.kind = NodeKind::Text;
    n.props.set_str("text", text);
    n.props.set_str("style", "body");
    return n;
}

static Node button_node(const std::string& id) {
    Node n;
    n.id = id;
    n.kind = NodeKind::Button;
    n.props.set_str("label", id);
    n.props.set_str("role", "normal");
    n.props.set_str("emphasis", "normal");
    n.events = {EventKind::Press};
    return n;
}

static Frame make_frame(uint64_t seq, Node root) {
    Frame f;
    f.sequence = seq;
    f.root = std::move(root);
    return f;
}

static void test_reconciler() {
    Props root_props;
    root_props.set_str("title", "T");
    root_props.set_str("appearance", "light");
    auto make_root = [&](std::vector<Node> children) {
        Node r;
        r.id = "root";
        r.kind = NodeKind::Root;
        r.props = root_props;
        r.children = std::move(children);
        return r;
    };
    {
        Reconciler r;
        Frame f1 = make_frame(2, make_root({text_node("a")}));
        ReconcileUpdate u = r.apply(f1);
        CHECK(u.accepted && !u.stale);
        CHECK_EQ(u.added.size(), size_t(2));
        ReconcileUpdate stale = r.apply(make_frame(1, f1.root));
        CHECK(!stale.accepted && stale.stale);
        CHECK(!r.apply(f1).accepted);
        CHECK_EQ(r.last_sequence(), uint64_t(2));
    }
    {
        Reconciler r;
        Frame f1 = make_frame(1, make_root({text_node("a"), text_node("b")}));
        r.apply(f1);
        Frame f2 = make_frame(2, make_root({text_node("a", "changed"), button_node("b"), text_node("c")}));
        ReconcileUpdate u = r.apply(f2);
        CHECK(u.accepted);
        CHECK(u.type_replaced == std::vector<std::string>{"b"});
        CHECK(u.added == std::vector<std::string>{"c"});
        CHECK(u.removed.empty());
        CHECK(std::find(u.updated.begin(), u.updated.end(), "a") != u.updated.end());
        CHECK(std::find(u.updated.begin(), u.updated.end(), "root") != u.updated.end());
        Frame f3 = make_frame(3, make_root({}));
        ReconcileUpdate rem = r.apply(f3);
        CHECK((rem.removed == std::vector<std::string>{"a", "b", "c"}));
        CHECK(rem.updated == std::vector<std::string>{"root"});
    }
    {
        Reconciler r;
        Frame f5 = make_frame(5, make_root({}));
        r.apply(f5);
        CHECK(!r.apply(make_frame(1, make_root({}))).accepted);
        r.reset();
        CHECK(r.apply(make_frame(1, make_root({}))).accepted);
    }
}

static void test_perf_n1() {
    CoreSession s(HostInfo(), std::nullopt, kViews, kEffects);
    Frame lab = s.dispatch(Event::select("nav", "lab"));
    size_t nodes = lab.root.node_count();
    CHECK(nodes >= 200);
    for (int i = 0; i < 50; ++i) s.dispatch(Event::lifecycle("tick"));
    std::vector<double> samples;
    for (int i = 0; i < 300; ++i) {
        auto t0 = std::chrono::steady_clock::now();
        Frame f = s.dispatch(Event::lifecycle("tick"));
        auto t1 = std::chrono::steady_clock::now();
        CHECK_EQ(f.root.node_count(), nodes);
        samples.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
    }
    std::sort(samples.begin(), samples.end());
    double p50 = samples[samples.size() / 2];
    double p95 = samples[static_cast<size_t>(double(samples.size() - 1) * 0.95)];
    std::cout << "perf N1 (C++ adapter) nodes=" << nodes << " p50=" << std::fixed << std::setprecision(3) << p50
              << "ms p95=" << p95 << "ms budget=4.000ms\n";
    CHECK(p95 < 4.0);
}

int main(int argc, char** argv) {
    std::string root = argc > 1 ? argv[1] : ".";
    try {
        test_manifest_and_startup_checks();
        test_conformance(root);
        test_golden_tamper_and_validation(root);
        test_trap_detection_and_restore();
        test_snapshot_migration_invalid_future_roundtrip();
        test_secret_redaction();
        test_multithread_serialization();
        test_field_sync();
        test_effects();
        test_recovery_policy();
        test_reconciler();
        test_perf_n1();
    } catch (const std::exception& e) {
        std::cerr << "UNEXPECTED EXCEPTION: " << e.what() << "\n";
        ++g_failures;
    }
    std::cout << "checks=" << g_checks << " failures=" << g_failures << "\n";
    if (g_failures == 0) std::cout << "portable C++ adapter tests: PASS\n";
    return g_failures == 0 ? 0 : 1;
}
