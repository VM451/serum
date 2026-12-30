#pragma once

#include "App.xaml.g.h"

namespace winrt::SerumReference::implementation {
struct App : AppT<App> {
    App();
    void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const& args);

  private:
    winrt::Microsoft::UI::Xaml::Window window_{nullptr};
};
}  // namespace winrt::SerumReference::implementation

namespace winrt::SerumReference::factory_implementation {
struct App : AppT<App, implementation::App> {};
}  // namespace winrt::SerumReference::factory_implementation
