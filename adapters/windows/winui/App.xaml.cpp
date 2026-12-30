#include "pch.h"
#include "App.xaml.h"

#include "MainWindow.xaml.h"

namespace winrt::SerumReference::implementation {
App::App() {
    InitializeComponent();
    // The reference app uses the system theme; high contrast and text scaling
    // come from Windows accessibility settings.
}

void App::OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&) {
    window_ = winrt::make<MainWindow>();
    window_.Activate();
}
}  // namespace winrt::SerumReference::implementation
