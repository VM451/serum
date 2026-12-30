#pragma once

#include "effects.hpp"

#include <functional>
#include <memory>

namespace serumwin {

/// Registers the host allowlist for the reference app on Windows:
///   http.request          -> winrt::Windows::Web::Http::HttpClient, HTTPS only
///   storage.get/set/remove-> ApplicationData.LocalSettings
///   secret.get/set/delete -> Windows.Security.Credentials.PasswordVault
///   reference.attention   -> taskbar flash + system sound (custom effect)
/// `post_to_ui` marshals the attention completion back to the UI thread.
std::shared_ptr<serum::EffectRegistry> make_platform_registry(std::function<void(std::function<void()>)> post_to_ui);

/// HWND used for the taskbar flash; set by MainWindow after activation.
void set_attention_window(void* hwnd);

}  // namespace serumwin
