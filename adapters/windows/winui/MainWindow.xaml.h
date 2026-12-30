#pragma once

#include "MainWindow.xaml.g.h"
#include "ReferenceHost.h"

#include <map>
#include <memory>
#include <string>

namespace winrt::SerumReference::implementation {

struct MainWindow : MainWindowT<MainWindow> {
    MainWindow();
    ~MainWindow();

  private:
    using Panel = winrt::Microsoft::UI::Xaml::Controls::Panel;
    using UIElement = winrt::Microsoft::UI::Xaml::UIElement;

    void OnClosed(winrt::Microsoft::UI::Xaml::Window const& sender, winrt::Microsoft::UI::Xaml::WindowEventArgs const& args);
    void RenderFrame(const serum::Frame& frame);
    winrt::Microsoft::UI::Xaml::UIElement BuildNode(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildText(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildButton(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildTextField(const serum::Node& node, bool secure);
    winrt::Microsoft::UI::Xaml::UIElement BuildToggle(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildPicker(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildList(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildStack(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildNavigation(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildCustom(const serum::Node& node);
    winrt::Microsoft::UI::Xaml::UIElement BuildDialogBody(const serum::Node& node);
    void ShowDialog(const serum::Node& node);
    void HideDialog();
    void ShowStartupError(const std::string& message);
    void ApplyShortcut(winrt::Microsoft::UI::Xaml::Controls::Button const& button, const std::string& shortcut, const std::string& node_id);
    void SyncFieldControls();
    static void DetachFromParent(UIElement const& element);
    static winrt::hstring H(const std::string& text) { return winrt::to_hstring(text); }

    std::shared_ptr<serumwin::ReferenceHost> host_;
    winrt::Microsoft::UI::Dispatching::DispatcherQueue queue_{nullptr};
    winrt::Microsoft::UI::Dispatching::DispatcherQueueTimer persistTimer_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::ContentDialog dialog_{nullptr};
    std::string dialogNodeId_;
    bool dialogActionTaken_ = false;

    std::map<std::string, winrt::Microsoft::UI::Xaml::Controls::TextBox> textBoxes_;
    std::map<std::string, winrt::Microsoft::UI::Xaml::Controls::PasswordBox> passwordBoxes_;
    std::map<std::string, winrt::Microsoft::UI::Xaml::Controls::ScrollViewer> listScrolls_;
    std::map<std::string, std::pair<uint64_t, uint64_t>> requestedRanges_;
    std::string focusedFieldId_;
    bool suppressEvents_ = false;
};

}  // namespace winrt::SerumReference::implementation

namespace winrt::SerumReference::factory_implementation {
struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {};
}  // namespace winrt::SerumReference::factory_implementation
