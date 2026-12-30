#include "async_effects.hpp"

#include <gio/gio.h>
#include <libsecret/secret.h>
#include <libsoup/soup.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

struct AsyncEffects::State {
    struct Request {
        std::weak_ptr<State> owner;
        uint64_t id = 0;
        std::string scope;
        GCancellable* cancel = g_cancellable_new();
        SoupMessage* message = nullptr;
        GInputStream* stream = nullptr;
        guint timer = 0;
        uint64_t bytes = 0;
        bool done = false;

        ~Request() {
            if (timer) {
                g_source_remove(timer);
                timer = 0;
            }
            g_clear_object(&stream);
            g_clear_object(&message);
            g_clear_object(&cancel);
        }
    };

    std::function<void(const serum::Event&)> deliver;
    std::map<uint64_t, std::shared_ptr<Request>> active;
    std::set<uint64_t> completed;
    SoupSession* soup = nullptr;
    bool alive = true;
};

namespace {

using State = AsyncEffects::State;
using Request = State::Request;
using Held = std::shared_ptr<Request>;

constexpr uint64_t kMaxResponseBytes = 16ull * 1024ull * 1024ull;
constexpr gsize kReadChunkBytes = 16384;

Held* hold(const Held& request) { return new Held(request); }

void complete(const Held& request, const char* status, const serum::Props& result, bool cancel_op) {
    if (request->done) return;
    request->done = true;
    if (request->timer) {
        g_source_remove(request->timer);
        request->timer = 0;
    }
    if (cancel_op && request->cancel) g_cancellable_cancel(request->cancel);
    g_clear_object(&request->stream);
    auto state = request->owner.lock();
    if (!state || !state->alive) return;
    state->active.erase(request->id);
    state->completed.insert(request->id);
    auto deliver = state->deliver;
    if (deliver) deliver(serum::Event::effect_result(request->id, status, result));
}

void finish(const Held& request, const char* status, const serum::Props& result = {}) {
    complete(request, status, result, false);
}

void failure(const Held& request, const std::string& message, bool cancel_op = false) {
    serum::Props result;
    result.set_str("message", message);
    complete(request, "failure", result, cancel_op);
}

bool allowed_http_method(const std::string& method) {
    return method == "GET" || method == "POST" || method == "PUT" || method == "PATCH" || method == "DELETE";
}

bool has_https_uri(SoupMessage* message) {
    GUri* uri = soup_message_get_uri(message);
    if (!uri) return false;
    const char* scheme = g_uri_get_scheme(uri);
    const char* host = g_uri_get_host(uri);
    return scheme && g_ascii_strcasecmp(scheme, "https") == 0 && host && host[0] != '\0';
}

void read_chunk(const Held& request);

void on_read(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Held> owner(static_cast<Held*>(data));
    Held request = *owner;
    GError* error = nullptr;
    GBytes* bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source), result, &error);
    if (request->done) {
        if (bytes) g_bytes_unref(bytes);
        g_clear_error(&error);
        return;
    }
    if (error) {
        failure(request, error->message ? error->message : "HTTP read failed", true);
        g_clear_error(&error);
        return;
    }
    if (!bytes) {
        failure(request, "HTTP stream returned an empty read result", true);
        return;
    }
    const gsize length = g_bytes_get_size(bytes);
    g_bytes_unref(bytes);
    if (length > kMaxResponseBytes - request->bytes) {
        failure(request, "HTTP response exceeds 16 MiB", true);
        return;
    }
    request->bytes += length;
    if (length > 0) {
        read_chunk(request);
        return;
    }
    serum::Props response;
    response.set_u64("status", soup_message_get_status(request->message));
    response.set_u64("bytes", request->bytes);
    finish(request, "success", response);
}

void read_chunk(const Held& request) {
    if (!request->stream || request->done) return;
    g_input_stream_read_bytes_async(request->stream, kReadChunkBytes, G_PRIORITY_DEFAULT,
                                    request->cancel, on_read, hold(request));
}

void on_http(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Held> owner(static_cast<Held*>(data));
    Held request = *owner;
    GError* error = nullptr;
    GInputStream* stream = soup_session_send_finish(SOUP_SESSION(source), result, &error);
    if (request->done) {
        g_clear_object(&stream);
        g_clear_error(&error);
        return;
    }
    if (error) {
        failure(request, error->message ? error->message : "HTTP request failed", true);
        g_clear_error(&error);
        return;
    }
    const guint status = soup_message_get_status(request->message);
    if (status < 200 || status >= 300) {
        g_clear_object(&stream);
        failure(request, "HTTP status " + std::to_string(status), true);
        return;
    }
    if (!stream) {
        failure(request, "HTTP response stream is missing", true);
        return;
    }
    request->stream = stream;
    read_chunk(request);
}

void on_secret_store(GObject*, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Held> owner(static_cast<Held*>(data));
    Held request = *owner;
    GError* error = nullptr;
    gboolean ok = secret_password_store_finish(result, &error);
    if (request->done) {
        g_clear_error(&error);
        return;
    }
    if (error) {
        failure(request, error->message ? error->message : "Secret Service store failed");
        g_clear_error(&error);
    } else if (ok) {
        finish(request, "success");
    } else {
        failure(request, "Secret Service could not store the value");
    }
}

void on_secret_get(GObject*, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Held> owner(static_cast<Held*>(data));
    Held request = *owner;
    GError* error = nullptr;
    char* value = secret_password_lookup_finish(result, &error);
    if (request->done) {
        if (value) secret_password_free(value);
        g_clear_error(&error);
        return;
    }
    if (error) {
        failure(request, error->message ? error->message : "Secret Service lookup failed");
        g_clear_error(&error);
    } else if (!value) {
        failure(request, "Secret was not found");
    } else {
        serum::Props response;
        response.set_str("value", value);
        finish(request, "success", response);
    }
    if (value) secret_password_free(value);
}

void on_secret_delete(GObject*, GAsyncResult* result, gpointer data) {
    std::unique_ptr<Held> owner(static_cast<Held*>(data));
    Held request = *owner;
    GError* error = nullptr;
    secret_password_clear_finish(result, &error);
    if (request->done) {
        g_clear_error(&error);
        return;
    }
    if (error) {
        failure(request, error->message ? error->message : "Secret Service delete failed");
        g_clear_error(&error);
    } else {
        finish(request, "success");
    }
}

void collect_scopes(const serum::Node& node, std::set<std::string>& scopes) {
    if (node.id.rfind("screen.", 0) == 0) scopes.insert(node.id);
    for (const auto& child : node.children) collect_scopes(child, scopes);
}

}  // namespace

AsyncEffects::AsyncEffects(std::function<void(const serum::Event&)> deliver)
    : state_(std::make_shared<State>()) {
    state_->deliver = std::move(deliver);
}

AsyncEffects::~AsyncEffects() {
    state_->alive = false;
    auto active = std::move(state_->active);
    state_->active.clear();
    for (const auto& item : active) {
        const auto& request = item.second;
        request->done = true;
        if (request->timer) {
            g_source_remove(request->timer);
            request->timer = 0;
        }
        if (request->cancel) g_cancellable_cancel(request->cancel);
    }
    if (state_->soup) {
        soup_session_abort(state_->soup);
        g_clear_object(&state_->soup);
    }
}

void AsyncEffects::cancel_all() {
    std::vector<Held> cancelled;
    for (const auto& item : state_->active) cancelled.push_back(item.second);
    for (const auto& request : cancelled) complete(request, "cancelled", {}, true);
}

void AsyncEffects::cancel_inactive(const serum::Node& root) {
    std::set<std::string> scopes{"app"};
    collect_scopes(root, scopes);
    std::vector<Held> cancelled;
    for (const auto& item : state_->active) {
        const auto& scope = item.second->scope;
        if (scope.rfind("screen.", 0) == 0 && !scopes.count(scope)) cancelled.push_back(item.second);
    }
    for (const auto& request : cancelled) complete(request, "cancelled", {}, true);
}

bool AsyncEffects::submit(const serum::Effect& effect) {
    const bool is_http = effect.kind == serum::proto::kEffectHTTPRequest;
    const bool is_secret_get = effect.kind == serum::proto::kEffectSecretGet;
    const bool is_secret_set = effect.kind == serum::proto::kEffectSecretSet;
    const bool is_secret_delete = effect.kind == serum::proto::kEffectSecretDelete;
    if (!is_http && !is_secret_get && !is_secret_set && !is_secret_delete) return false;
    if (!state_->alive) return true;
    if (state_->active.count(effect.request_id) || state_->completed.count(effect.request_id)) return true;

    auto request = std::make_shared<Request>();
    request->owner = state_;
    request->id = effect.request_id;
    request->scope = effect.scope;
    state_->active[request->id] = request;

    const guint timeout = static_cast<guint>(
        std::min<uint64_t>(std::max<uint64_t>(effect.timeout_ms, serum::proto::kMinEffectTimeoutMs),
                           serum::proto::kMaxEffectTimeoutMs));
    request->timer = g_timeout_add_full(
        G_PRIORITY_DEFAULT, timeout,
        +[](gpointer data) -> gboolean {
            Held request = *static_cast<Held*>(data);
            request->timer = 0;
            complete(request, "timeout", {}, true);
            return G_SOURCE_REMOVE;
        },
        hold(request), +[](gpointer data) { delete static_cast<Held*>(data); });

    if (is_http) {
        const auto url = effect.payload.str("url").value_or("");
        const auto method = effect.payload.str("method").value_or("GET");
        if (url.rfind("https://", 0) != 0 || url.size() > 2048 || !allowed_http_method(method)) {
            failure(request, "Only HTTPS GET, POST, PUT, PATCH, and DELETE requests are supported");
            return true;
        }
        request->message = soup_message_new(method.c_str(), url.c_str());
        if (!request->message || !has_https_uri(request->message)) {
            failure(request, "Invalid HTTPS URL");
            return true;
        }
        soup_message_add_flags(request->message, SOUP_MESSAGE_NO_REDIRECT);
        if (method == "POST" || method == "PUT" || method == "PATCH") {
            if (auto body = effect.payload.str("body")) {
                GBytes* bytes = g_bytes_new(body->data(), body->size());
                soup_message_set_request_body_from_bytes(request->message, "application/octet-stream", bytes);
                g_bytes_unref(bytes);
            }
        }
        if (!state_->soup) state_->soup = soup_session_new();
        soup_session_send_async(state_->soup, request->message, G_PRIORITY_DEFAULT,
                                request->cancel, on_http, hold(request));
        return true;
    }

    const auto key = effect.payload.str("key").value_or("");
    if (key.empty()) {
        failure(request, "Missing secret key");
        return true;
    }
    std::optional<std::string> secret_value;
    if (is_secret_set) {
        secret_value = effect.payload.str("value");
        if (!secret_value) {
            failure(request, "Missing secret value");
            return true;
        }
    }
    SecretSchema* schema = secret_schema_new("org.serum.Reference", SECRET_SCHEMA_NONE,
                                             "key", SECRET_SCHEMA_ATTRIBUTE_STRING, nullptr);
    if (is_secret_get) {
        secret_password_lookup(schema, request->cancel, on_secret_get, hold(request),
                               "key", key.c_str(), nullptr);
    } else if (is_secret_delete) {
        secret_password_clear(schema, request->cancel, on_secret_delete, hold(request),
                              "key", key.c_str(), nullptr);
    } else {
        secret_password_store(schema, SECRET_COLLECTION_DEFAULT, "Serum secret", secret_value->c_str(),
                              request->cancel, on_secret_store, hold(request),
                              "key", key.c_str(), nullptr);
    }
    secret_schema_unref(schema);
    return true;
}
