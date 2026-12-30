#include "pch.h"
#include "PlatformEffects.h"

#include <winrt/Windows.Security.Credentials.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Web.Http.h>

#include <atomic>

namespace serumwin {
namespace {

using namespace winrt::Windows::Web::Http;
using winrt::Windows::Security::Credentials::PasswordCredential;
using winrt::Windows::Security::Credentials::PasswordVault;
using winrt::Windows::Storage::ApplicationData;

std::atomic<HWND> g_attention_hwnd{nullptr};

// ---------------------------------------------------------------------------
// http.request: HTTPS only, TLS runs in the Windows platform stack.

struct HttpTask final : serum::EffectTask {
    std::atomic<bool> cancelled{false};
    void cancel() override { cancelled.store(true); }
};

class HttpsHandler final : public serum::EffectHandler {
  public:
    std::shared_ptr<serum::EffectTask> start(const serum::Effect& effect, serum::EffectFinish finish) override {
        auto raw = effect.payload.str("url");
        if (!raw || raw->rfind("https://", 0) != 0) {
            finish(serum::EffectOutcome::failure("Only HTTPS URLs are allowed."));
            return nullptr;
        }
        auto task = std::make_shared<HttpTask>();
        const std::string method = effect.payload.str("method").value_or("GET");
        const auto body = effect.payload.str("body");
        run_async(*raw, method, body, task, finish);
        return task;
    }

  private:
    static winrt::fire_and_forget run_async(std::string url, std::string method, std::optional<std::string> body,
                                            std::shared_ptr<HttpTask> task, serum::EffectFinish finish) {
        auto keep_alive = task;
        co_await winrt::resume_background();
        try {
            HttpClient client;
            HttpMethod http_method = (method == "POST") ? HttpMethod::Post() : HttpMethod::Get();
            HttpRequestMessage request(http_method, winrt::Windows::Foundation::Uri(winrt::to_hstring(url)));
            if (body) {
                request.Content(HttpStringContent(winrt::to_hstring(*body)));
            }
            HttpResponseMessage response = co_await client.SendRequestAsync(request);
            uint32_t status = static_cast<uint32_t>(response.StatusCode());
            auto buffer = co_await response.Content().ReadAsBufferAsync();
            uint64_t bytes = buffer.Length();
            if (keep_alive->cancelled.load()) {
                finish(serum::EffectOutcome{serum::EffectOutcome::Status::Cancelled, serum::Props()});
                co_return;
            }
            if (status >= 200 && status < 300) {
                serum::Props result;
                result.set_u64("status", status);
                result.set_u64("bytes", bytes);
                finish(serum::EffectOutcome::success(result));
            } else {
                finish(serum::EffectOutcome::failure("HTTP status " + std::to_string(status)));
            }
        } catch (const winrt::hresult_error& e) {
            finish(serum::EffectOutcome::failure(winrt::to_string(e.message())));
        } catch (...) {
            finish(serum::EffectOutcome::failure("Network request failed."));
        }
    }
};

// ---------------------------------------------------------------------------
// storage.*: ApplicationData.LocalSettings (the Windows UserDefaults).

class LocalSettingsStorageHandler final : public serum::EffectHandler {
  public:
    std::shared_ptr<serum::EffectTask> start(const serum::Effect& effect, serum::EffectFinish finish) override {
        auto key = effect.payload.str("key");
        if (!key || key->empty()) {
            finish(serum::EffectOutcome::failure("Storage key is missing."));
            return nullptr;
        }
        const std::string full = "serum." + *key;
        const winrt::hstring hkey = winrt::to_hstring(full);
        try {
            auto values = ApplicationData::Current().LocalSettings().Values();
            if (effect.kind == "storage.get") {
                if (values.HasKey(hkey)) {
                    auto value = winrt::unbox_value_or<winrt::hstring>(values.Lookup(hkey), L"");
                    serum::Props result;
                    result.set_str("value", winrt::to_string(value));
                    finish(serum::EffectOutcome::success(result));
                } else {
                    finish(serum::EffectOutcome::failure("No value for key '" + *key + "'."));
                }
            } else if (effect.kind == "storage.set") {
                values.Insert(hkey, winrt::box_value(winrt::to_hstring(effect.payload.str("value").value_or(""))));
                finish(serum::EffectOutcome::success());
            } else if (effect.kind == "storage.remove") {
                if (values.HasKey(hkey)) values.Remove(hkey);
                finish(serum::EffectOutcome::success());
            } else {
                finish(serum::EffectOutcome::failure("Unsupported storage effect '" + effect.kind + "'."));
            }
        } catch (const winrt::hresult_error& e) {
            finish(serum::EffectOutcome::failure(winrt::to_string(e.message())));
        }
        return nullptr;
    }
};

// ---------------------------------------------------------------------------
// secret.*: PasswordVault (the Windows Keychain).

class VaultSecretHandler final : public serum::EffectHandler {
  public:
    std::shared_ptr<serum::EffectTask> start(const serum::Effect& effect, serum::EffectFinish finish) override {
        auto key = effect.payload.str("key");
        if (!key || key->empty()) {
            finish(serum::EffectOutcome::failure("Secret key is missing."));
            return nullptr;
        }
        const winrt::hstring resource = winrt::to_hstring("serum.reference:" + *key);
        const winrt::hstring user = L"serum";
        try {
            PasswordVault vault;
            if (effect.kind == "secret.get") {
                try {
                    PasswordCredential credential = vault.Retrieve(resource, user);
                    serum::Props result;
                    result.set_str("value", winrt::to_string(credential.Password()));
                    finish(serum::EffectOutcome::success(result));
                } catch (const winrt::hresult_error&) {
                    finish(serum::EffectOutcome::failure("No secret for key '" + *key + "'."));
                }
            } else if (effect.kind == "secret.set") {
                remove_quietly(vault, resource, user);
                vault.Add(PasswordCredential(resource, user, winrt::to_hstring(effect.payload.str("value").value_or(""))));
                finish(serum::EffectOutcome::success());
            } else if (effect.kind == "secret.delete") {
                remove_quietly(vault, resource, user);
                finish(serum::EffectOutcome::success());
            } else {
                finish(serum::EffectOutcome::failure("Unsupported secret effect '" + effect.kind + "'."));
            }
        } catch (const winrt::hresult_error& e) {
            finish(serum::EffectOutcome::failure(winrt::to_string(e.message())));
        }
        return nullptr;
    }

  private:
    static void remove_quietly(PasswordVault& vault, const winrt::hstring& resource, const winrt::hstring& user) {
        try {
            vault.Remove(vault.Retrieve(resource, user));
        } catch (const winrt::hresult_error&) {
            // Not present: nothing to remove.
        }
    }
};

// ---------------------------------------------------------------------------
// reference.attention: custom effect. Flash the taskbar button and beep.

class AttentionHandler final : public serum::EffectHandler {
  public:
    explicit AttentionHandler(std::function<void(std::function<void()>)> post) : post_(std::move(post)) {}

    std::shared_ptr<serum::EffectTask> start(const serum::Effect&, serum::EffectFinish finish) override {
        post_([finish]() {
            HWND hwnd = g_attention_hwnd.load();
            if (hwnd != nullptr) {
                FLASHWINFO info{};
                info.cbSize = sizeof(info);
                info.hwnd = hwnd;
                info.dwFlags = FLASHW_ALL | FLASHW_TIMERNOFG;
                info.uCount = 3;
                info.dwTimeout = 0;
                FlashWindowEx(&info);
            }
            MessageBeep(MB_ICONASTERISK);
            finish(serum::EffectOutcome::success());
        });
        return nullptr;
    }

  private:
    std::function<void(std::function<void()>)> post_;
};

}  // namespace

void set_attention_window(void* hwnd) { g_attention_hwnd.store(static_cast<HWND>(hwnd)); }

std::shared_ptr<serum::EffectRegistry> make_platform_registry(std::function<void(std::function<void()>)> post_to_ui) {
    auto registry = std::make_shared<serum::EffectRegistry>();
    registry->register_handler("http.request", std::make_shared<HttpsHandler>());
    auto storage = std::make_shared<LocalSettingsStorageHandler>();
    registry->register_handler("storage.get", storage);
    registry->register_handler("storage.set", storage);
    registry->register_handler("storage.remove", storage);
    auto secrets = std::make_shared<VaultSecretHandler>();
    registry->register_handler("secret.get", secrets);
    registry->register_handler("secret.set", secrets);
    registry->register_handler("secret.delete", secrets);
    registry->register_handler("reference.attention", std::make_shared<AttentionHandler>(std::move(post_to_ui)));
    return registry;
}

}  // namespace serumwin
