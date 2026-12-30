#include <jni.h>

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "codec.hpp"
#include "session.hpp"

namespace {

std::vector<uint8_t> read_bytes(JNIEnv* env, jbyteArray input) {
    if (!input) return {};
    const jsize count = env->GetArrayLength(input);
    if (count < 0) throw std::runtime_error("Negative JNI byte array length");
    std::vector<uint8_t> value(static_cast<size_t>(count));
    if (count > 0) {
        env->GetByteArrayRegion(input, 0, count, reinterpret_cast<jbyte*>(value.data()));
        if (env->ExceptionCheck()) throw std::runtime_error("Failed to read JNI byte array");
    }
    return value;
}

std::string read_utf8(JNIEnv* env, jbyteArray input) {
    const std::vector<uint8_t> raw = read_bytes(env, input);
    return std::string(reinterpret_cast<const char*>(raw.data()), raw.size());
}

jbyteArray to_jbytes(JNIEnv* env, const uint8_t* data, size_t count) {
    if (count > static_cast<size_t>(INT32_MAX)) {
        throw std::runtime_error("Response exceeds JNI limit");
    }
    jbyteArray result = env->NewByteArray(static_cast<jsize>(count));
    if (!result) return nullptr;
    if (count > 0) {
        env->SetByteArrayRegion(result, 0, static_cast<jsize>(count),
                                reinterpret_cast<const jbyte*>(data));
        if (env->ExceptionCheck()) {
            env->DeleteLocalRef(result);
            return nullptr;
        }
    }
    return result;
}

jbyteArray to_jbytes(JNIEnv* env, const std::string& value) {
    return to_jbytes(env, reinterpret_cast<const uint8_t*>(value.data()), value.size());
}

std::string rewrite_platform_label(std::string message) {
    const std::string needle = "for platform windows";
    const size_t pos = message.find(needle);
    if (pos != std::string::npos) {
        message.replace(pos, needle.size(), "for platform android");
    }
    return message;
}

std::string ascii_safe(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char c : input) {
        out.push_back((c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?');
    }
    return out;
}

jstring new_utf8_string(JNIEnv* env, const std::string& text) {
    jbyteArray raw = to_jbytes(env, text);
    if (!raw) return nullptr;
    jclass string_cls = env->FindClass("java/lang/String");
    jstring charset = env->NewStringUTF("UTF-8");
    jmethodID ctor = string_cls
        ? env->GetMethodID(string_cls, "<init>", "([BLjava/lang/String;)V")
        : nullptr;
    jstring result = nullptr;
    if (string_cls && charset && ctor && !env->ExceptionCheck()) {
        result = static_cast<jstring>(env->NewObject(string_cls, ctor, raw, charset));
    }
    if (charset) env->DeleteLocalRef(charset);
    if (string_cls) env->DeleteLocalRef(string_cls);
    env->DeleteLocalRef(raw);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (result) env->DeleteLocalRef(result);
        return nullptr;
    }
    return result;
}

void throw_exception(JNIEnv* env, const char* class_name, const std::string& message,
                     bool with_trap_code = false, int32_t trap_code = 0) {
    if (env->ExceptionCheck()) return;
    jclass cls = env->FindClass(class_name);
    if (!cls) return;
    jstring jmsg = new_utf8_string(env, message);
    if (jmsg) {
        jmethodID ctor = with_trap_code
            ? env->GetMethodID(cls, "<init>", "(Ljava/lang/String;I)V")
            : env->GetMethodID(cls, "<init>", "(Ljava/lang/String;)V");
        jobject obj = nullptr;
        if (ctor && !env->ExceptionCheck()) {
            obj = with_trap_code
                ? env->NewObject(cls, ctor, jmsg, static_cast<jint>(trap_code))
                : env->NewObject(cls, ctor, jmsg);
        }
        env->DeleteLocalRef(jmsg);
        if (obj && !env->ExceptionCheck()) {
            env->Throw(static_cast<jthrowable>(obj));
            env->DeleteLocalRef(obj);
            env->DeleteLocalRef(cls);
            return;
        }
        if (obj) env->DeleteLocalRef(obj);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    env->ThrowNew(cls, ascii_safe(message).c_str());
    env->DeleteLocalRef(cls);
}

void throw_error(JNIEnv* env, const std::exception& error) {
    const std::string msg = rewrite_platform_label(error.what());
    if (const auto* core = dynamic_cast<const serum::CoreError*>(&error);
        core && core->kind() == serum::CoreError::Kind::Trap) {
        throw_exception(env, "org/serum/reference/NativeCore$CoreTrapException",
                        msg, true, core->trap_code());
        return;
    }
    throw_exception(env, "java/lang/IllegalStateException", msg);
}

void append_node_json(std::string& out, const serum::Node& node) {
    out += "{\"id\":";
    out += serum::json_quote(node.id);
    out += ",\"kind\":";
    out += serum::json_quote(serum::node_kind_name(node.kind));
    out += ",\"props\":";
    out += serum::json_dump(node.props, false);
    out += ",\"children\":[";
    for (size_t i = 0; i < node.children.size(); ++i) {
        if (i) out += ',';
        append_node_json(out, node.children[i]);
    }
    out += "],\"events\":[";
    for (size_t i = 0; i < node.events.size(); ++i) {
        if (i) out += ',';
        out += serum::json_quote(serum::event_kind_name(node.events[i]));
    }
    out += "]}";
}

// Serializes the validated frame directly with unredacted effect payloads so
// secret.set forwards the real value into AndroidKeyStore instead of "<redacted>".
std::string frame_json(const serum::Frame& frame) {
    std::string out;
    out.reserve(512);
    out += "{\"version\":";
    out += std::to_string(frame.version);
    out += ",\"sequence\":";
    out += std::to_string(frame.sequence);
    out += ",\"root\":";
    append_node_json(out, frame.root);
    out += ",\"effects\":[";
    for (size_t i = 0; i < frame.effects.size(); ++i) {
        if (i) out += ',';
        const serum::Effect& effect = frame.effects[i];
        out += "{\"request_id\":";
        out += std::to_string(effect.request_id);
        out += ",\"kind\":";
        out += serum::json_quote(effect.kind);
        out += ",\"timeout_ms\":";
        out += std::to_string(effect.timeout_ms);
        out += ",\"scope\":";
        out += serum::json_quote(effect.scope);
        out += ",\"payload\":";
        out += serum::json_dump(effect.payload, false);
        out += '}';
    }
    out += "]}";
    return out;
}

uint64_t require_non_negative(jlong value, const char* name) {
    if (value < 0) throw std::runtime_error(std::string(name) + " must be non-negative");
    return static_cast<uint64_t>(value);
}

serum::CoreSession& session_ref(jlong handle) {
    if (!handle) throw std::runtime_error("Serum session is closed");
    return *reinterpret_cast<serum::CoreSession*>(handle);
}

jbyteArray dispatch_and_encode(JNIEnv* env, jlong handle, const serum::Event& event) {
    return to_jbytes(env, frame_json(session_ref(handle).dispatch(event)));
}

}  // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_org_serum_reference_NativeCore_create(JNIEnv* env, jclass, jbyteArray saved,
                                           jbyteArray locale, jboolean dark,
                                           jlong text_scale, jboolean reduce_motion,
                                           jboolean high_contrast) {
    try {
        serum::HostInfo host;
        host.platform = "android";
        std::string loc = read_utf8(env, locale);
        if (loc.empty() || loc == "und") loc = "en-US";
        host.locale = loc;
        host.appearance = dark ? "dark" : "light";
        const int64_t scale = std::clamp<int64_t>(static_cast<int64_t>(text_scale), 50, 300);
        host.text_scale = static_cast<uint64_t>(scale);
        host.reduce_motion = reduce_motion == JNI_TRUE;
        host.high_contrast = high_contrast == JNI_TRUE;

        std::optional<serum::Bytes> snapshot;
        if (saved) snapshot = read_bytes(env, saved);

        const std::set<std::string> views{"reference.status"};
        const std::set<std::string> effects{"reference.attention"};
        return reinterpret_cast<jlong>(new serum::CoreSession(host, snapshot, views, effects));
    } catch (const std::exception& error) {
        throw_error(env, error);
        return 0;
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_serum_reference_NativeCore_dispatch(JNIEnv* env, jclass, jlong handle, jint kind,
                                             jbyteArray node, jbyteArray text,
                                             jlong num1, jlong num2) {
    try {
        const std::string id = read_utf8(env, node);
        const std::string value = read_utf8(env, text);
        serum::Event event;
        switch (kind) {
            case 1: event = serum::Event::press(id); break;
            case 2: {
                serum::Props payload;
                payload.set_u64("revision", require_non_negative(num1, "revision"));
                payload.set_str("text", value);
                event = serum::Event::change(id, payload);
                break;
            }
            case 3: event = serum::Event::submit(id); break;
            case 4: event = serum::Event::focus(id); break;
            case 5: event = serum::Event::select(id, value); break;
            case 6:
                event = serum::Event::range(id,
                                            require_non_negative(num1, "first"),
                                            require_non_negative(num2, "visible"));
                break;
            case 7: event = serum::Event::dismiss(id); break;
            case 8: event = serum::Event::action(id, value); break;
            case 9: event = serum::Event::back(id); break;
            case 12:
                event.node = "app";
                event.kind = serum::EventKind::DebugTrap;
                event.payload.set_str("trigger", value.empty() ? "host" : value);
                break;
            default:
                throw std::runtime_error("Unsupported event tag: " + std::to_string(kind));
        }
        return dispatch_and_encode(env, handle, event);
    } catch (const std::exception& error) {
        throw_error(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_serum_reference_NativeCore_dispatchToggle(JNIEnv* env, jclass, jlong handle,
                                                   jbyteArray node, jboolean checked) {
    try {
        serum::Props payload;
        payload.set_bool("checked", checked == JNI_TRUE);
        return dispatch_and_encode(env, handle, serum::Event::change(read_utf8(env, node), payload));
    } catch (const std::exception& error) {
        throw_error(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_serum_reference_NativeCore_dispatchLifecycle(JNIEnv* env, jclass, jlong handle,
                                                      jbyteArray name, jbyteArray extra_key,
                                                      jbyteArray extra_value) {
    try {
        serum::Props extras;
        if (extra_key && extra_value) {
            const std::string key = read_utf8(env, extra_key);
            if (!key.empty()) extras.set_str(key, read_utf8(env, extra_value));
        }
        return dispatch_and_encode(env, handle, serum::Event::lifecycle(read_utf8(env, name), extras));
    } catch (const std::exception& error) {
        throw_error(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_serum_reference_NativeCore_dispatchEffectResult(JNIEnv* env, jclass, jlong handle,
                                                         jlong request_id, jbyteArray status,
                                                         jbyteArray value, jbyteArray message) {
    try {
        const uint64_t id = require_non_negative(request_id, "request_id");
        if (id == 0) throw std::runtime_error("request_id must be greater than zero");
        const std::string st = read_utf8(env, status);
        if (st.empty()) throw std::runtime_error("effect result status must not be empty");
        serum::Props result;
        if (value) result.set_str("value", read_utf8(env, value));
        if (message) result.set_str("message", read_utf8(env, message));
        return dispatch_and_encode(env, handle, serum::Event::effect_result(id, st, result));
    } catch (const std::exception& error) {
        throw_error(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_serum_reference_NativeCore_dispatchHttpResult(JNIEnv* env, jclass, jlong handle,
                                                       jlong request_id, jbyteArray status,
                                                       jlong http_status, jlong byte_count) {
    try {
        const uint64_t id = require_non_negative(request_id, "request_id");
        if (id == 0) throw std::runtime_error("request_id must be greater than zero");
        const std::string st = read_utf8(env, status);
        if (st.empty()) throw std::runtime_error("effect result status must not be empty");
        serum::Props result;
        result.set_u64("status", require_non_negative(http_status, "http_status"));
        result.set_u64("bytes", require_non_negative(byte_count, "byte_count"));
        return dispatch_and_encode(env, handle, serum::Event::effect_result(id, st, result));
    } catch (const std::exception& error) {
        throw_error(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_serum_reference_NativeCore_snapshot(JNIEnv* env, jclass, jlong handle) {
    try {
        const serum::Bytes snapshot = session_ref(handle).snapshot();
        return to_jbytes(env, snapshot.data(), snapshot.size());
    } catch (const std::exception& error) {
        throw_error(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_serum_reference_NativeCore_destroy(JNIEnv*, jclass, jlong handle) {
    delete reinterpret_cast<serum::CoreSession*>(handle);
}
