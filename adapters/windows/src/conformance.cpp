#include "conformance.hpp"

#include "codec.hpp"
#include "mini_json.hpp"
#include "session.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace serum {
namespace {

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read file: " + path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

Bytes read_bytes(const std::filesystem::path& path) {
    std::string s = read_file(path);
    return Bytes(s.begin(), s.end());
}

std::optional<EventKind> kind_from_name(const std::string& name) {
    if (name == "press") return EventKind::Press;
    if (name == "change") return EventKind::Change;
    if (name == "submit") return EventKind::Submit;
    if (name == "focus") return EventKind::Focus;
    if (name == "select") return EventKind::Select;
    if (name == "range") return EventKind::Range;
    if (name == "dismiss") return EventKind::Dismiss;
    if (name == "action") return EventKind::Action;
    if (name == "back") return EventKind::Back;
    if (name == "lifecycle") return EventKind::Lifecycle;
    if (name == "effect_result") return EventKind::EffectResult;
    return std::nullopt;
}

Event event_from_json(const JsonValue& obj, const std::string& label) {
    const JsonValue* node = obj.field("node");
    const JsonValue* kind = obj.field("kind");
    if (!node || node->type != JsonValue::Type::Str || !kind || kind->type != JsonValue::Type::Str) {
        throw std::runtime_error(label + ": bad event JSON");
    }
    auto k = kind_from_name(kind->str);
    if (!k) throw std::runtime_error(label + ": unknown event kind " + kind->str);
    Event ev;
    ev.node = node->str;
    ev.kind = *k;
    if (const JsonValue* props = obj.field("props")) {
        auto parsed = props_from_json_object(*props);
        if (!parsed) throw std::runtime_error(label + ": bad event props");
        ev.payload = *parsed;
    }
    return ev;
}

bool value_matches(const Value& actual, const JsonValue& expected) {
    switch (expected.type) {
        case JsonValue::Type::Str: return actual.kind == Value::Kind::Str && actual.s == expected.str;
        case JsonValue::Type::Num: return actual.kind == Value::Kind::U64 && actual.u == expected.num;
        case JsonValue::Type::Bool: return actual.kind == Value::Kind::Bool && actual.b == expected.b;
        default: return false;
    }
}

void check_props(const Props& actual, const JsonValue& expected, const std::string& what, ConformanceSummary& sum) {
    if (expected.type != JsonValue::Type::Obj) {
        sum.failures.push_back(what + ": expected props must be an object");
        return;
    }
    for (const auto& kv : expected.obj) {
        ++sum.checks;
        const Value* value = actual.find(kv.first);
        if (!value) {
            sum.failures.push_back(what + ": missing prop " + kv.first);
        } else if (!value_matches(*value, kv.second)) {
            sum.failures.push_back(what + ": prop " + kv.first + " has an unexpected value");
        }
    }
}

void check_node(const Frame& frame, const JsonValue& exp, const std::string& label, ConformanceSummary& sum) {
    const JsonValue* id_v = exp.field("id");
    std::string id = id_v && id_v->type == JsonValue::Type::Str ? id_v->str : "";
    ++sum.checks;
    const Node* node = frame.find(id);
    if (!node) {
        sum.failures.push_back(label + ": node " + id + " is missing");
        return;
    }
    if (const JsonValue* props = exp.field("props")) {
        check_props(node->props, *props, label + " node " + id, sum);
    }
    if (const JsonValue* rows_len = exp.field("rows_len")) {
        if (rows_len->type == JsonValue::Type::Num) {
            ++sum.checks;
            auto rows = node->props.table("rows");
            size_t got = rows ? rows->size() : 0;
            if (got != rows_len->num) {
                sum.failures.push_back(label + ": node " + id + " rows length " + std::to_string(got) + ", expected " +
                                       std::to_string(rows_len->num));
            }
        }
    }
}

void check_expectations(const Frame& frame, const JsonValue& expect, const std::string& label, ConformanceSummary& sum) {
    for (const char* key : {"node", "node2"}) {
        if (const JsonValue* node_exp = expect.field(key)) check_node(frame, *node_exp, label, sum);
    }
    if (const JsonValue* exists = expect.field("exists"); exists && exists->type == JsonValue::Type::Arr) {
        for (const auto& item : exists->arr) {
            if (item.type != JsonValue::Type::Str) continue;
            ++sum.checks;
            if (!frame.find(item.str)) sum.failures.push_back(label + ": node " + item.str + " is missing");
        }
    }
    if (const JsonValue* absent = expect.field("absent"); absent && absent->type == JsonValue::Type::Arr) {
        for (const auto& item : absent->arr) {
            if (item.type != JsonValue::Type::Str) continue;
            ++sum.checks;
            if (frame.find(item.str)) sum.failures.push_back(label + ": node " + item.str + " must be absent");
        }
    }
    if (const JsonValue* effects = expect.field("effects"); effects && effects->type == JsonValue::Type::Arr) {
        ++sum.checks;
        if (frame.effects.size() != effects->arr.size()) {
            sum.failures.push_back(label + ": " + std::to_string(frame.effects.size()) + " effects, expected " +
                                   std::to_string(effects->arr.size()));
        } else {
            for (size_t i = 0; i < effects->arr.size(); ++i) {
                const JsonValue& exp = effects->arr[i];
                const JsonValue* type = exp.field("type");
                std::string kind = type && type->type == JsonValue::Type::Str ? type->str : "";
                if (frame.effects[i].kind != kind) {
                    sum.failures.push_back(label + ": effect " + std::to_string(i) + " is " + frame.effects[i].kind + ", expected " + kind);
                }
                if (const JsonValue* props = exp.field("props")) {
                    check_props(frame.effects[i].payload, *props, label + " effect " + std::to_string(i), sum);
                }
            }
        }
    }
    if (expect.field("json_contains") || expect.field("json_not_contains")) {
        std::string dump = json_dump(frame);
        if (const JsonValue* contains = expect.field("json_contains"); contains && contains->type == JsonValue::Type::Arr) {
            for (const auto& item : contains->arr) {
                if (item.type != JsonValue::Type::Str) continue;
                ++sum.checks;
                if (dump.find(item.str) == std::string::npos) sum.failures.push_back(label + ": JSON dump does not contain " + item.str);
            }
        }
        if (const JsonValue* not_contains = expect.field("json_not_contains"); not_contains && not_contains->type == JsonValue::Type::Arr) {
            for (const auto& item : not_contains->arr) {
                if (item.type != JsonValue::Type::Str) continue;
                ++sum.checks;
                if (dump.find(item.str) != std::string::npos) sum.failures.push_back(label + ": JSON dump must not contain " + item.str);
            }
        }
    }
}

}  // namespace

ConformanceSummary run_conformance_dir(const std::string& scenarios_dir, const std::string& golden_dir) {
    ConformanceSummary sum;
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(scenarios_dir)) {
        if (entry.path().extension() == ".json") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());

    const std::set<std::string> views = {"reference.status"};
    const std::set<std::string> effects = {"reference.attention"};

    for (const auto& file : files) {
        JsonValue doc = parse_json(read_file(file));
        const JsonValue* name_v = doc.field("name");
        if (!name_v || name_v->type != JsonValue::Type::Str) {
            sum.failures.push_back(file.filename().string() + ": missing scenario name");
            continue;
        }
        const std::string name = name_v->str;
        HostInfo host;
        if (const JsonValue* h = doc.field("host")) {
            if (auto v = h->field("platform"); v && v->type == JsonValue::Type::Str) host.platform = v->str;
            if (auto v = h->field("locale"); v && v->type == JsonValue::Type::Str) host.locale = v->str;
            if (auto v = h->field("appearance"); v && v->type == JsonValue::Type::Str) host.appearance = v->str;
        }
        std::optional<Bytes> saved;
        if (const JsonValue* hex = doc.field("snapshot_hex"); hex && hex->type == JsonValue::Type::Str) {
            saved = hex_decode(hex->str);
        }
        const JsonValue* steps = doc.field("steps");
        if (!steps || steps->type != JsonValue::Type::Arr) {
            sum.failures.push_back(name + ": missing steps");
            continue;
        }
        ++sum.scenarios;
        std::unique_ptr<CoreSession> session;
        try {
            session = std::make_unique<CoreSession>(host, saved, views, effects);
        } catch (const std::exception& e) {
            sum.failures.push_back(name + ": could not create instance: " + e.what());
            continue;
        }
        uint64_t seq = 0;
        for (size_t idx = 0; idx < steps->arr.size(); ++idx) {
            const JsonValue& step = steps->arr[idx];
            std::string label = name + "." + std::to_string(idx);
            if (const JsonValue* step_name = step.field("name"); step_name && step_name->type == JsonValue::Type::Str) {
                label += " " + step_name->str;
            }
            try {
                const JsonValue* relaunch = step.field("relaunch");
                if (relaunch && relaunch->type == JsonValue::Type::Bool && relaunch->b) {
                    Bytes snap = session->snapshot();
                    session->destroy();
                    session = std::make_unique<CoreSession>(host, std::optional<Bytes>(snap), views, effects);
                    seq = 0;
                }
                const JsonValue* event_v = step.field("event");
                if (!event_v) {
                    sum.failures.push_back(label + ": missing event");
                    continue;
                }
                Event ev = event_from_json(*event_v, label);
                Frame frame = session->dispatch(ev);
                ++seq;
                ++sum.steps;
                if (frame.sequence != seq) {
                    sum.failures.push_back(label + ": sequence " + std::to_string(frame.sequence) + ", expected " + std::to_string(seq));
                }
                // Compare with the golden frame encoded in Blood.
                std::filesystem::path golden_path = std::filesystem::path(golden_dir) / (name + "." + std::to_string(idx) + ".bin");
                Frame golden = decode_frame(read_bytes(golden_path));
                if (!(frame == golden)) {
                    sum.failures.push_back(label + ": frame differs from Blood golden frame");
                }
                if (const JsonValue* expect = step.field("expect")) {
                    check_expectations(frame, *expect, label, sum);
                }
            } catch (const std::exception& e) {
                sum.failures.push_back(label + ": " + e.what());
            }
        }
    }
    return sum;
}

}  // namespace serum
