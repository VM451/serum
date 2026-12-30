#include "pch.h"
#include "MainWindow.xaml.h"

#include <microsoft.ui.xaml.window.h>

#include <cmath>

namespace winrt::SerumReference::implementation {
namespace {
namespace ui = winrt::Microsoft::UI::Xaml;
namespace ctl = winrt::Microsoft::UI::Xaml::Controls;
namespace media = winrt::Microsoft::UI::Xaml::Media;
namespace input = winrt::Microsoft::UI::Xaml::Input;
namespace automation = winrt::Microsoft::UI::Xaml::Automation;

constexpr double kRowHeight = 28.0;
constexpr uint64_t kVirtualizeThreshold = 200;

double spacing_points(const serum::Props& props) {
    static const double steps[] = {0, 4, 8, 12, 16, 24, 32};
    uint64_t step = props.u64("spacing").value_or(0);
    return steps[std::min<uint64_t>(step, 6)];
}

bool has_event(const serum::Node& node, serum::EventKind kind) {
    return std::find(node.events.begin(), node.events.end(), kind) != node.events.end();
}

const serum::Node* find_first(const serum::Node& node, serum::NodeKind kind) {
    if (node.kind == kind) return &node;
    for (const auto& child : node.children) {
        if (const auto* hit = find_first(child, kind)) return hit;
    }
    return nullptr;
}

ui::Thickness insets(double all) { return ui::Thickness{all, all, all, all}; }

std::wstring trim_w(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t");
    return s.substr(a, b - a + 1);
}

bool parse_shortcut(const std::string& spec, winrt::Windows::System::VirtualKey& key_out,
                    winrt::Windows::System::VirtualKeyModifiers& mods_out) {
    std::wstring text = trim_w(winrt::to_hstring(spec).c_str());
    if (text.empty()) return false;
    winrt::Windows::System::VirtualKeyModifiers mods = winrt::Windows::System::VirtualKeyModifiers::None;
    std::wstring key_token;
    size_t start = 0;
    while (start <= text.size()) {
        size_t plus = text.find(L'+', start);
        std::wstring part = trim_w(text.substr(start, plus == std::wstring::npos ? std::wstring::npos : plus - start));
        start = plus == std::wstring::npos ? text.size() + 1 : plus + 1;
        if (part.empty()) continue;
        std::wstring lower = part;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
        if (lower == L"cmdorctrl" || lower == L"cmd" || lower == L"command" || lower == L"meta" || lower == L"ctrl" || lower == L"control") {
            mods = mods | winrt::Windows::System::VirtualKeyModifiers::Control;
        } else if (lower == L"shift") {
            mods = mods | winrt::Windows::System::VirtualKeyModifiers::Shift;
        } else if (lower == L"alt" || lower == L"option" || lower == L"opt") {
            mods = mods | winrt::Windows::System::VirtualKeyModifiers::Menu;
        } else {
            key_token = lower;
        }
    }
    if (key_token.empty()) return false;
    std::optional<winrt::Windows::System::VirtualKey> key;
    if (key_token == L"return" || key_token == L"enter") key = winrt::Windows::System::VirtualKey::Enter;
    else if (key_token == L"escape" || key_token == L"esc") key = winrt::Windows::System::VirtualKey::Escape;
    else if (key_token == L"space") key = winrt::Windows::System::VirtualKey::Space;
    else if (key_token == L"tab") key = winrt::Windows::System::VirtualKey::Tab;
    else if (key_token == L"delete" || key_token == L"backspace") key = winrt::Windows::System::VirtualKey::Back;
    else if (key_token.size() == 1) {
        wchar_t c = key_token[0];
        if (c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - L'a' + L'A');
        if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) key = static_cast<winrt::Windows::System::VirtualKey>(c);
    } else if (key_token.size() >= 2 && key_token[0] == L'f') {
        int n = _wtoi(key_token.c_str() + 1);
        if (n >= 1 && n <= 12) key = static_cast<winrt::Windows::System::VirtualKey>(0x70 + n - 1);
    }
    if (!key) return false;
    key_out = *key;
    mods_out = mods;
    return true;
}

std::string default_storage_dir() {
    try {
        auto path = winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path();
        return winrt::to_string(path) + "\\serum";
    } catch (...) {
        const wchar_t* local = _wgetenv(L"LOCALAPPDATA");
        std::wstring base = local ? local : L".";
        return winrt::to_string(base + L"\\SerumReference");
    }
}

std::string detect_appearance() {
    try {
        winrt::Windows::UI::ViewManagement::UISettings settings;
        auto background = settings.GetColorValue(winrt::Windows::UI::ViewManagement::UIColorType::Background);
        double luminance = (0.2126 * background.R + 0.7152 * background.G + 0.0722 * background.B) / 255.0;
        return luminance < 0.5 ? "dark" : "light";
    } catch (...) {
        return "light";
    }
}

std::string detect_locale() {
    try {
        auto languages = winrt::Windows::Globalization::ApplicationLanguages::Languages();
        if (languages.Size() > 0) return winrt::to_string(languages.GetAt(0));
    } catch (...) {
    }
    return "en-US";
}
}  // namespace

MainWindow::MainWindow() {
    InitializeComponent();
    Title(L"Serum Reference");
    try {
        auto native = this->try_as<::IWindowNative>();
        HWND hwnd = nullptr;
        if (native && SUCCEEDED(native->get_WindowHandle(&hwnd))) {
            serumwin::set_attention_window(hwnd);
            if (auto app_window = this->AppWindow()) {
                app_window.Resize({980, 720});
            }
        }
    } catch (...) {
    }

    queue_ = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();

    serumwin::ReferenceHost::Callbacks callbacks;
    callbacks.on_frame = [this](const serum::Frame& frame) { RenderFrame(frame); };
    callbacks.on_diagnostic = [this](const std::string& message) {
        DiagnosticText().Text(H(message));
    };
    callbacks.on_notification = [this](const std::string& message) {
        Banner().Message(H(message));
        Banner().IsOpen(true);
    };
    callbacks.on_busy = [this](bool busy) {
        BusyRing().Visibility(busy ? ui::Visibility::Visible : ui::Visibility::Collapsed);
        BusyRing().IsActive(busy);
    };
    host_ = std::make_shared<serumwin::ReferenceHost>(callbacks, default_storage_dir());
    host_->set_poster([queue = queue_](std::function<void()> fn) {
        if (!queue) return;
        queue.TryEnqueue([fn = std::move(fn)]() { fn(); });
    });
    host_->system_appearance(detect_appearance());
    host_->system_locale(detect_locale());

    Closed({this, &MainWindow::OnClosed});

    persistTimer_ = queue_.CreateTimer();
    persistTimer_.Interval(std::chrono::milliseconds(750));
    persistTimer_.Tick([this](auto const&, auto const&) {
        if (host_) host_->persist_now();
    });
    persistTimer_.Start();

    if (!host_->start()) {
        ShowStartupError(host_->startup_error());
    }
}

MainWindow::~MainWindow() {
    if (persistTimer_) persistTimer_.Stop();
    if (host_) host_->shutdown();
    serumwin::set_attention_window(nullptr);
}

void MainWindow::OnClosed(ui::Window const&, ui::WindowEventArgs const&) {
    if (persistTimer_) persistTimer_.Stop();
    if (host_) host_->shutdown();
}

void MainWindow::ShowStartupError(const std::string& message) {
    Content().Children().Clear();
    ContentScroll().Visibility(ui::Visibility::Collapsed);
    ToolbarPanel().Visibility(ui::Visibility::Collapsed);
    auto panel = StartupPanel();
    panel.Children().Clear();
    ctl::TextBlock title;
    title.Text(L"Serum could not start");
    title.FontSize(24);
    title.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
    ctl::TextBlock body;
    body.Text(H(message));
    body.TextWrapping(ui::TextWrapping::Wrap);
    body.IsTextSelectionEnabled(true);
    automation::AutomationProperties::SetName(body, H(message));
    ctl::TextBlock platform;
    platform.Text(L"Platform: windows");
    platform.FontSize(12);
    platform.Opacity(0.7);
    panel.Children().Append(title);
    panel.Children().Append(body);
    panel.Children().Append(platform);
    panel.Visibility(ui::Visibility::Visible);
}

// ---------------------------------------------------------------------------
// Rendering

void MainWindow::DetachFromParent(ui::UIElement const& element) {
    if (!element) return;
    if (auto fe = element.try_as<ui::FrameworkElement>()) {
        if (auto panel = fe.Parent().try_as<ctl::Panel>()) {
            uint32_t index = 0;
            if (panel.Children().IndexOf(element, index)) {
                panel.Children().RemoveAt(index);
            }
        }
    }
}

void MainWindow::ApplyShortcut(ctl::Button const& button, const std::string& shortcut, const std::string& node_id) {
    winrt::Windows::System::VirtualKey key;
    winrt::Windows::System::VirtualKeyModifiers mods;
    if (!parse_shortcut(shortcut, key, mods)) return;
    input::KeyboardAccelerator accelerator;
    accelerator.Key(key);
    accelerator.Modifiers(mods);
    std::weak_ptr<serumwin::ReferenceHost> weak = host_;
    accelerator.Invoked([weak, node_id](input::KeyboardAccelerator const&, input::KeyboardAcceleratorInvokedEventArgs const& args) {
        args.Handled(true);
        if (auto host = weak.lock()) host->press(node_id);
    });
    button.KeyboardAccelerators().Append(accelerator);
}

void MainWindow::RenderFrame(const serum::Frame& frame) {
    if (!host_) return;
    if (!host_->startup_error().empty()) {
        ShowStartupError(host_->startup_error());
        return;
    }
    suppressEvents_ = true;

    auto& toolbar_panel = ToolbarPanel();
    toolbar_panel.Children().Clear();
    for (const auto& child : frame.root.children) {
        if (child.kind != serum::NodeKind::Toolbar) continue;
        for (const auto& item : child.children) {
            if (item.kind != serum::NodeKind::ToolbarItem && item.kind != serum::NodeKind::Button) continue;
            const std::string label = item.props.str("label").value_or("");
            ctl::Button button;
            button.Content(winrt::box_value(H(label)));
            automation::AutomationProperties::SetName(button, H(label));
            ApplyShortcut(button, item.props.str("shortcut").value_or(""), item.id);
            std::weak_ptr<serumwin::ReferenceHost> weak = host_;
            std::string id = item.id;
            button.Click([weak, id](winrt::Windows::Foundation::IInspectable const&, ui::RoutedEventArgs const&) {
                if (auto host = weak.lock()) host->press(id);
            });
            toolbar_panel.Children().Append(button);
        }
    }

    auto& content = Content();
    content.Children().Clear();
    for (const auto& child : frame.root.children) {
        using serum::NodeKind;
        if (child.kind == NodeKind::Toolbar || child.kind == NodeKind::Menu || child.kind == NodeKind::Dialog ||
            child.kind == NodeKind::Sheet) {
            continue;
        }
        if (auto element = BuildNode(child)) content.Children().Append(element);
    }

    const serum::Node* dialog_node = find_first(frame.root, serum::NodeKind::Dialog);
    if (!dialog_node) dialog_node = find_first(frame.root, serum::NodeKind::Sheet);
    if (dialog_node) {
        ShowDialog(*dialog_node);
    } else {
        HideDialog();
    }

    suppressEvents_ = false;
    SyncFieldControls();

    if (!focusedFieldId_.empty()) {
        auto it = textBoxes_.find(focusedFieldId_);
        if (it != textBoxes_.end()) {
            try {
                it->second.Focus(ui::FocusState::Programmatic);
            } catch (...) {
            }
        }
    }
}

UIElement MainWindow::BuildNode(const serum::Node& node) {
    using serum::NodeKind;
    switch (node.kind) {
        case NodeKind::Root: return BuildStack(node);
        case NodeKind::Text: return BuildText(node);
        case NodeKind::Button: return BuildButton(node);
        case NodeKind::TextField: return BuildTextField(node, false);
        case NodeKind::SecureField: return BuildTextField(node, true);
        case NodeKind::Toggle: return BuildToggle(node);
        case NodeKind::Picker: return BuildPicker(node);
        case NodeKind::List: return BuildList(node);
        case NodeKind::Stack: return BuildStack(node);
        case NodeKind::Navigation: return BuildNavigation(node);
        case NodeKind::Custom: return BuildCustom(node);
        case NodeKind::Spacer: {
            ctl::Border spacer;
            spacer.Height(8);
            return spacer;
        }
        case NodeKind::Scroll: {
            ctl::ScrollViewer scroll;
            ctl::StackPanel panel;
            const bool horizontal = node.props.str("axis").value_or("vertical") == "horizontal";
            if (horizontal) {
                panel.Orientation(ctl::Orientation::Horizontal);
                panel.Spacing(12);
                scroll.HorizontalScrollBarVisibility(ctl::ScrollBarVisibility::Auto);
            } else {
                scroll.VerticalScrollBarVisibility(ctl::ScrollBarVisibility::Auto);
            }
            for (const auto& child : node.children) {
                if (auto element = BuildNode(child)) panel.Children().Append(element);
            }
            scroll.Content(panel);
            return scroll;
        }
        case NodeKind::Image: {
            const std::string asset = node.props.str("asset").value_or("");
            const std::string alt = node.props.str("alt").value_or("");
            const std::string size = node.props.str("size").value_or("medium");
            const double side = size == "small" ? 32.0 : (size == "large" ? 128.0 : 64.0);
            ctl::Image image;
            if (!asset.empty()) {
                try {
                    media::Imaging::BitmapImage bitmap(winrt::Windows::Foundation::Uri(H("ms-appx:///Assets/" + asset)));
                    image.Source(bitmap);
                } catch (...) {
                }
            }
            if (!image.Source()) {
                image.Width(side);
                image.Height(side);
            }
            if (size != "fill") {
                image.Width(side);
                image.Height(side);
            } else {
                image.Stretch(media::Stretch::Uniform);
                image.HorizontalAlignment(ui::HorizontalAlignment::Stretch);
            }
            automation::AutomationProperties::SetName(image, H(alt));
            return image;
        }
        case NodeKind::Progress: {
            ctl::StackPanel panel;
            panel.Spacing(4);
            const std::string label = node.props.str("label").value_or("");
            if (!label.empty()) {
                ctl::TextBlock caption;
                caption.Text(H(label));
                caption.FontSize(12);
                caption.Opacity(0.75);
                panel.Children().Append(caption);
            }
            ctl::ProgressBar bar;
            if (node.props.bool_value("indeterminate").value_or(false)) {
                bar.IsIndeterminate(true);
            } else {
                bar.Minimum(0);
                bar.Maximum(100);
                bar.Value(static_cast<double>(node.props.u64("value").value_or(0)));
            }
            automation::AutomationProperties::SetName(bar, H(label));
            panel.Children().Append(bar);
            return panel;
        }
        case NodeKind::Dialog:
        case NodeKind::Sheet:
        case NodeKind::Toolbar:
        case NodeKind::ToolbarItem:
        case NodeKind::Menu:
        case NodeKind::MenuItem:
            return nullptr;
        default:
            return nullptr;
    }
}

UIElement MainWindow::BuildText(const serum::Node& node) {
    ctl::TextBlock block;
    const std::string text = node.props.str("text").value_or("");
    block.Text(H(text));
    block.TextWrapping(ui::TextWrapping::Wrap);
    const std::string style = node.props.str("style").value_or("body");
    double size = 14.0;
    bool strong = false;
    if (style == "title") { size = 26.0; strong = true; }
    else if (style == "subtitle") { size = 20.0; strong = true; }
    else if (style == "headline") { size = 16.0; strong = true; }
    else if (style == "caption") { size = 12.0; }
    else if (style == "mono") { size = 13.0; block.FontFamily(media::FontFamily(L"Consolas")); }
    block.FontSize(size);
    if (strong) block.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
    if (style == "caption") block.Opacity(0.75);
    block.IsTextSelectionEnabled(true);
    automation::AutomationProperties::SetName(block, H(text));
    return block;
}

UIElement MainWindow::BuildButton(const serum::Node& node) {
    ctl::Button button;
    const std::string label = node.props.str("label").value_or("");
    button.Content(winrt::box_value(H(label)));
    const std::string role = node.props.str("role").value_or("normal");
    const std::string emphasis = node.props.str("emphasis").value_or("normal");
    if (role == "primary" || emphasis == "primary" || emphasis == "prominent") {
        try {
            button.Style(ui::Application::Current().Resources().Lookup(L"AccentButtonStyle").try_as<ui::Style>());
        } catch (...) {
        }
    }
    if (role == "destructive") {
        button.Foreground(media::SolidColorBrush(winrt::Windows::UI::ColorHelper::FromArgb(255, 196, 43, 28)));
    }
    button.IsEnabled(node.props.bool_value("enabled").value_or(true));
    automation::AutomationProperties::SetName(button, H(label));
    ApplyShortcut(button, node.props.str("shortcut").value_or(""), node.id);
    std::weak_ptr<serumwin::ReferenceHost> weak = host_;
    std::string id = node.id;
    button.Click([weak, id](winrt::Windows::Foundation::IInspectable const&, ui::RoutedEventArgs const&) {
        if (auto host = weak.lock()) host->press(id);
    });
    return button;
}

UIElement MainWindow::BuildTextField(const serum::Node& node, bool secure) {
    ctl::StackPanel wrapper;
    wrapper.Spacing(4);
    const std::string label = node.props.str("label").value_or("");
    ctl::TextBlock caption;
    caption.Text(H(label));
    caption.FontSize(12);
    caption.Opacity(0.75);
    wrapper.Children().Append(caption);
    const std::string id = node.id;
    std::weak_ptr<serumwin::ReferenceHost> weak = host_;
    const bool enabled = node.props.bool_value("enabled").value_or(true);

    if (!secure) {
        ctl::TextBox box{nullptr};
        auto existing = textBoxes_.find(id);
        if (existing != textBoxes_.end()) {
            box = existing->second;
            DetachFromParent(box);
        } else {
            box = ctl::TextBox();
            textBoxes_[id] = box;
            box.TextChanged([this, weak, id](winrt::Windows::Foundation::IInspectable const& sender, ctl::TextChangedEventArgs const&) {
                if (suppressEvents_) return;
                auto host = weak.lock();
                if (!host) return;
                if (host->field_model(id).composing()) return;
                auto tb = sender.as<ctl::TextBox>();
                host->text_changed(id, winrt::to_string(tb.Text()));
            });
            box.TextCompositionStarted([weak, id](winrt::Windows::Foundation::IInspectable const&, ctl::TextCompositionStartedEventArgs const&) {
                if (auto host = weak.lock()) host->composition_started(id);
            });
            box.TextCompositionEnded([this, weak, id](winrt::Windows::Foundation::IInspectable const& sender, ctl::TextCompositionEndedEventArgs const&) {
                auto host = weak.lock();
                if (!host) return;
                auto tb = sender.as<ctl::TextBox>();
                auto adopt = host->composition_ended(id, winrt::to_string(tb.Text()));
                if (adopt) {
                    suppressEvents_ = true;
                    tb.Text(winrt::to_hstring(*adopt));
                    suppressEvents_ = false;
                    tb.SelectionStart(static_cast<int32_t>(tb.Text().size()));
                }
            });
            box.GotFocus([this, weak, id](winrt::Windows::Foundation::IInspectable const&, ui::RoutedEventArgs const&) {
                focusedFieldId_ = id;
                if (auto host = weak.lock()) host->focus(id);
            });
            box.LostFocus([this, id](winrt::Windows::Foundation::IInspectable const&, ui::RoutedEventArgs const&) {
                if (focusedFieldId_ == id) focusedFieldId_.clear();
            });
        }
        suppressEvents_ = true;
        if (auto placeholder = node.props.str("placeholder")) box.PlaceholderText(H(*placeholder));
        box.IsEnabled(enabled);
        box.Text(H(host_->field_model(id).text()));
        suppressEvents_ = false;
        automation::AutomationProperties::SetName(box, H(label));
        wrapper.Children().Append(box);
    } else {
        ctl::PasswordBox box{nullptr};
        auto existing = passwordBoxes_.find(id);
        if (existing != passwordBoxes_.end()) {
            box = existing->second;
            DetachFromParent(box);
        } else {
            box = ctl::PasswordBox();
            passwordBoxes_[id] = box;
            box.PasswordChanged([this, weak, id](winrt::Windows::Foundation::IInspectable const& sender, ui::RoutedEventArgs const&) {
                if (suppressEvents_) return;
                auto host = weak.lock();
                if (!host) return;
                auto pb = sender.as<ctl::PasswordBox>();
                host->text_changed(id, winrt::to_string(pb.Password()));
            });
            box.GotFocus([this, weak, id](winrt::Windows::Foundation::IInspectable const&, ui::RoutedEventArgs const&) {
                focusedFieldId_ = id;
                if (auto host = weak.lock()) host->focus(id);
            });
            box.LostFocus([this, id](winrt::Windows::Foundation::IInspectable const&, ui::RoutedEventArgs const&) {
                if (focusedFieldId_ == id) focusedFieldId_.clear();
            });
        }
        if (auto placeholder = node.props.str("placeholder")) box.PlaceholderText(H(*placeholder));
        box.IsEnabled(enabled);
        automation::AutomationProperties::SetName(box, H(label));
        wrapper.Children().Append(box);
    }
    return wrapper;
}

UIElement MainWindow::BuildToggle(const serum::Node& node) {
    const std::string label = node.props.str("label").value_or("");
    const std::string id = node.id;
    std::weak_ptr<serumwin::ReferenceHost> weak = host_;
    ctl::CheckBox box;
    box.Content(winrt::box_value(H(label)));
    suppressEvents_ = true;
    box.IsChecked(node.props.bool_value("checked").value_or(false));
    suppressEvents_ = false;
    automation::AutomationProperties::SetName(box, H(label));
    ctl::RoutedEventHandler handler = [this, weak, id](winrt::Windows::Foundation::IInspectable const& sender, ui::RoutedEventArgs const&) {
        if (suppressEvents_) return;
        auto host = weak.lock();
        if (!host) return;
        auto cb = sender.as<ctl::CheckBox>();
        bool checked = false;
        if (auto value = cb.IsChecked()) checked = value.Value();
        host->toggle(id, checked);
    };
    box.Checked(handler);
    box.Unchecked(handler);
    return box;
}

UIElement MainWindow::BuildPicker(const serum::Node& node) {
    ctl::StackPanel row;
    row.Orientation(ctl::Orientation::Horizontal);
    row.Spacing(8);
    const std::string label = node.props.str("label").value_or("");
    ctl::TextBlock caption;
    caption.Text(H(label));
    caption.VerticalAlignment(ui::VerticalAlignment::Center);
    row.Children().Append(caption);

    ctl::ComboBox combo;
    const std::string selected = node.props.str("selected").value_or("");
    std::vector<std::string> keys;
    int32_t selected_index = -1;
    const auto options = node.props.table("options").value_or(std::vector<serum::Props>{});
    suppressEvents_ = true;
    for (size_t i = 0; i < options.size(); ++i) {
        const std::string key = options[i].str("key").value_or("");
        const std::string text = options[i].str("label").value_or(key);
        keys.push_back(key);
        ctl::ComboBoxItem item;
        item.Content(winrt::box_value(H(text)));
        combo.Items().Append(item);
        if (key == selected) selected_index = static_cast<int32_t>(i);
    }
    if (selected_index >= 0) combo.SelectedIndex(selected_index);
    suppressEvents_ = false;
    automation::AutomationProperties::SetName(combo, H(label));
    std::weak_ptr<serumwin::ReferenceHost> weak = host_;
    const std::string id = node.id;
    combo.SelectionChanged([this, weak, id, keys](winrt::Windows::Foundation::IInspectable const& sender, ctl::SelectionChangedEventArgs const&) {
        if (suppressEvents_) return;
        auto host = weak.lock();
        if (!host) return;
        auto cb = sender.as<ctl::ComboBox>();
        int32_t index = cb.SelectedIndex();
        if (index < 0 || index >= static_cast<int32_t>(keys.size())) return;
        if (keys[static_cast<size_t>(index)] == selected) return;
        host->select(id, keys[static_cast<size_t>(index)]);
    });
    row.Children().Append(combo);
    return row;
}

UIElement MainWindow::BuildList(const serum::Node& node) {
    const std::string id = node.id;
    const std::string label = node.props.str("label").value_or("List");
    const std::string selected = node.props.str("selected").value_or("");
    const auto rows = node.props.table("rows").value_or(std::vector<serum::Props>{});
    const uint64_t count = node.props.u64("count").value_or(rows.size());
    const uint64_t first = node.props.u64("first").value_or(0);
    const bool windowed = count > kVirtualizeThreshold;
    const bool selectable = has_event(node, serum::EventKind::Select);
    std::weak_ptr<serumwin::ReferenceHost> weak = host_;

    auto make_row = [weak, id, selectable, selected](const serum::Props& row) {
        ctl::Button button;
        const std::string key = row.str("key").value_or("");
        const std::string text = row.str("label").value_or(key);
        button.Content(winrt::box_value(H(text)));
        button.HorizontalAlignment(ui::HorizontalAlignment::Stretch);
        button.HorizontalContentAlignment(ui::HorizontalAlignment::Left);
        button.Height(kRowHeight - 2.0);
        button.Padding(ui::Thickness{8, 0, 8, 0});
        button.CornerRadius(ui::CornerRadius{4, 4, 4, 4});
        if (key == selected) {
            button.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        }
        automation::AutomationProperties::SetName(button, H(text));
        if (selectable) {
            button.Click([weak, id, key](winrt::Windows::Foundation::IInspectable const&, ui::RoutedEventArgs const&) {
                if (auto host = weak.lock()) host->select(id, key);
            });
        }
        return button;
    };

    ctl::ScrollViewer scroll{nullptr};
    if (windowed) {
        auto existing = listScrolls_.find(id);
        if (existing != listScrolls_.end()) {
            scroll = existing->second;
            DetachFromParent(scroll);
        } else {
            scroll = ctl::ScrollViewer();
            listScrolls_[id] = scroll;
            scroll.Height(360);
            scroll.VerticalScrollBarVisibility(ctl::ScrollBarVisibility::Auto);
            scroll.HorizontalScrollBarVisibility(ctl::ScrollBarVisibility::Disabled);
            scroll.ViewChanged([this, weak, id](winrt::Windows::Foundation::IInspectable const& sender, ctl::ScrollViewChangedEventArgs const&) {
                auto host = weak.lock();
                if (!host) return;
                auto sv = sender.as<ctl::ScrollViewer>();
                uint64_t new_first = static_cast<uint64_t>(sv.VerticalOffset() / kRowHeight);
                uint64_t visible = static_cast<uint64_t>(std::ceil(sv.ViewportHeight() / kRowHeight)) + 1;
                auto& last = requestedRanges_[id];
                if (last.first == new_first && last.second == visible) return;
                last = {new_first, visible};
                host->list_range(id, new_first, visible);
            });
        }
        ctl::Canvas canvas;
        canvas.Height(static_cast<double>(count) * kRowHeight);
        canvas.Width(420);
        for (size_t i = 0; i < rows.size(); ++i) {
            auto button = make_row(rows[i]);
            button.Width(400);
            ctl::Canvas::SetTop(button, static_cast<double>(first + i) * kRowHeight + 1.0);
            ctl::Canvas::SetLeft(button, 1.0);
            canvas.Children().Append(button);
        }
        scroll.Content(canvas);
        requestedRanges_[id] = {first, rows.size()};
    } else {
        ctl::StackPanel panel;
        panel.Spacing(0);
        for (const auto& row : rows) panel.Children().Append(make_row(row));
        scroll = ctl::ScrollViewer();
        scroll.MaxHeight(360);
        scroll.VerticalScrollBarVisibility(ctl::ScrollBarVisibility::Auto);
        scroll.Content(panel);
    }
    automation::AutomationProperties::SetName(scroll, H(label));
    return scroll;
}

UIElement MainWindow::BuildStack(const serum::Node& node) {
    ctl::StackPanel panel;
    const std::string direction = node.props.str("direction").value_or("vertical");
    panel.Orientation(direction == "horizontal" ? ctl::Orientation::Horizontal : ctl::Orientation::Vertical);
    const bool screen = node.id.rfind("screen.", 0) == 0;
    if (screen) {
        panel.Padding(insets(16));
        panel.HorizontalAlignment(ui::HorizontalAlignment::Stretch);
    }
    double spacing = spacing_points(node.props);
    if (screen && spacing == 0) spacing = 8;
    panel.Spacing(spacing);
    for (const auto& child : node.children) {
        if (auto element = BuildNode(child)) panel.Children().Append(element);
    }
    return panel;
}

UIElement MainWindow::BuildNavigation(const serum::Node& node) {
    ctl::Grid grid;
    ctl::ColumnDefinition sidebar;
    sidebar.Width(ui::GridLength(220));
    ctl::ColumnDefinition detail;
    detail.Width(ui::GridLength(1, ui::GridUnitType::Star));
    grid.ColumnDefinitions().Append(sidebar);
    grid.ColumnDefinitions().Append(detail);

    const auto items = node.props.table("items").value_or(std::vector<serum::Props>{});
    const auto path = node.props.strs("path").value_or(std::vector<std::string>{});
    const std::string current = path.empty() ? "" : path.front();
    std::vector<std::string> keys;
    int32_t selected_index = -1;

    ctl::ListView list;
    list.SelectionMode(ctl::ListViewSelectionMode::Single);
    suppressEvents_ = true;
    for (size_t i = 0; i < items.size(); ++i) {
        const std::string key = items[i].str("key").value_or("");
        const std::string text = items[i].str("label").value_or(key);
        keys.push_back(key);
        ctl::ListViewItem item;
        ctl::TextBlock item_text;
        item_text.Text(H(text));
        item_text.Padding(ui::Thickness{8, 8, 8, 8});
        item.Content(item_text);
        automation::AutomationProperties::SetName(item, H(text));
        list.Items().Append(item);
        if (key == current) selected_index = static_cast<int32_t>(i);
    }
    if (selected_index >= 0) list.SelectedIndex(selected_index);
    suppressEvents_ = false;
    automation::AutomationProperties::SetName(list, L"Sections");
    std::weak_ptr<serumwin::ReferenceHost> weak = host_;
    const std::string id = node.id;
    list.SelectionChanged([this, weak, id, keys](winrt::Windows::Foundation::IInspectable const& sender, ctl::SelectionChangedEventArgs const&) {
        if (suppressEvents_) return;
        auto host = weak.lock();
        if (!host) return;
        auto lv = sender.as<ctl::ListView>();
        int32_t index = lv.SelectedIndex();
        if (index < 0 || index >= static_cast<int32_t>(keys.size())) return;
        host->select(id, keys[static_cast<size_t>(index)]);
    });

    ctl::ScrollViewer detail_scroll;
    detail_scroll.VerticalScrollBarVisibility(ctl::ScrollBarVisibility::Auto);
    ctl::StackPanel detail_panel;
    for (const auto& child : node.children) {
        if (auto element = BuildNode(child)) detail_panel.Children().Append(element);
    }
    detail_scroll.Content(detail_panel);
    ctl::Grid::SetColumn(list, 0);
    ctl::Grid::SetColumn(detail_scroll, 1);
    grid.Children().Append(list);
    grid.Children().Append(detail_scroll);
    return grid;
}

UIElement MainWindow::BuildCustom(const serum::Node& node) {
    const std::string name = node.props.str("name").value_or("");
    if (name != "reference.status") {
        // Startup refuses missing registrations; this fallback is diagnostic only.
        ctl::TextBlock fallback;
        fallback.Text(H("Missing custom view '" + name + "' for platform windows"));
        fallback.FontSize(12);
        return fallback;
    }
    const std::string state = node.props.str("state").value_or("ok");
    const std::string label = node.props.str("label").value_or("Status");
    const std::string detail = node.props.str("detail").value_or("");
    winrt::Windows::UI::Color tint = winrt::Windows::UI::ColorHelper::FromArgb(255, 46, 160, 67);
    if (state == "busy") tint = winrt::Windows::UI::ColorHelper::FromArgb(255, 202, 138, 4);
    else if (state != "ok") tint = winrt::Windows::UI::ColorHelper::FromArgb(255, 196, 43, 28);

    ctl::Border badge;
    badge.CornerRadius(ui::CornerRadius{12, 12, 12, 12});
    badge.Padding(ui::Thickness{10, 4, 10, 4});
    badge.Background(media::SolidColorBrush(winrt::Windows::UI::ColorHelper::FromArgb(24, 128, 128, 128)));
    badge.HorizontalAlignment(ui::HorizontalAlignment::Left);
    ctl::StackPanel row;
    row.Orientation(ctl::Orientation::Horizontal);
    row.Spacing(6);
    ctl::Shapes::Ellipse dot;
    dot.Width(10);
    dot.Height(10);
    dot.Fill(media::SolidColorBrush(tint));
    dot.VerticalAlignment(ui::VerticalAlignment::Center);
    row.Children().Append(dot);
    ctl::TextBlock label_text;
    label_text.Text(H(label));
    label_text.FontSize(12);
    label_text.VerticalAlignment(ui::VerticalAlignment::Center);
    row.Children().Append(label_text);
    if (!detail.empty()) {
        ctl::TextBlock detail_text;
        detail_text.Text(H(detail));
        detail_text.FontSize(12);
        detail_text.Opacity(0.75);
        detail_text.VerticalAlignment(ui::VerticalAlignment::Center);
        row.Children().Append(detail_text);
    }
    badge.Child(row);
    automation::AutomationProperties::SetName(badge, H(label + (detail.empty() ? "" : ": " + detail)));
    return badge;
}

// ---------------------------------------------------------------------------
// Dialogs

UIElement MainWindow::BuildDialogBody(const serum::Node& node) {
    ctl::StackPanel panel;
    panel.Spacing(12);
    const std::string message = node.props.str("message").value_or("");
    if (!message.empty()) {
        ctl::TextBlock text;
        text.Text(H(message));
        text.TextWrapping(ui::TextWrapping::Wrap);
        panel.Children().Append(text);
    }
    for (const auto& child : node.children) {
        if (auto element = BuildNode(child)) panel.Children().Append(element);
    }
    return panel;
}

void MainWindow::ShowDialog(const serum::Node& node) {
    if (dialog_ && dialogNodeId_ == node.id) return;
    HideDialog();
    dialogActionTaken_ = false;
    dialogNodeId_ = node.id;
    const std::string id = node.id;
    std::weak_ptr<serumwin::ReferenceHost> weak = host_;

    ctl::ContentDialog dialog;
    try {
        dialog.XamlRoot(Content().XamlRoot());
    } catch (...) {
    }
    const std::string title = node.props.str("title").value_or("");
    dialog.Title(winrt::box_value(H(title)));
    dialog.Content(BuildDialogBody(node));
    const auto actions = node.props.table("actions").value_or(std::vector<serum::Props>{});
    if (!actions.empty()) {
        const std::string key = actions[0].str("key").value_or("");
        dialog.PrimaryButtonText(H(actions[0].str("label").value_or(key)));
        dialog.PrimaryButtonClick([this, weak, id, key](ctl::ContentDialog const&, ctl::ContentDialogButtonClickEventArgs const&) {
            dialogActionTaken_ = true;
            if (auto host = weak.lock()) host->dialog_action(id, key);
        });
    }
    if (actions.size() > 1) {
        const std::string key = actions[1].str("key").value_or("");
        dialog.SecondaryButtonText(H(actions[1].str("label").value_or(key)));
        dialog.SecondaryButtonClick([this, weak, id, key](ctl::ContentDialog const&, ctl::ContentDialogButtonClickEventArgs const&) {
            dialogActionTaken_ = true;
            if (auto host = weak.lock()) host->dialog_action(id, key);
        });
    }
    dialog.CloseButtonText(L"Close");
    dialog.Closing([weak, id, this](ctl::ContentDialog const&, ctl::ContentDialogClosingEventArgs const& args) {
        if (args.Result() == ctl::ContentDialogResult::None && !dialogActionTaken_) {
            auto host = weak.lock();
            if (host && host->frame().find(id) != nullptr) host->dismiss(id);
        }
    });
    dialog_ = dialog;
    dialog.ShowAsync();
}

void MainWindow::HideDialog() {
    if (!dialog_) return;
    auto dialog = dialog_;
    dialog_ = nullptr;
    dialogNodeId_.clear();
    try {
        dialog.Hide();
    } catch (...) {
    }
}

// ---------------------------------------------------------------------------
// Field synchronization

void MainWindow::SyncFieldControls() {
    if (!host_) return;
    suppressEvents_ = true;
    for (auto& entry : textBoxes_) {
        const std::string& id = entry.first;
        auto& box = entry.second;
        auto& model = host_->field_model(id);
        if (winrt::to_string(box.Text()) != model.text()) {
            box.Text(H(model.text()));
            box.SelectionStart(static_cast<int32_t>(box.Text().size()));
        }
    }
    suppressEvents_ = false;
}

}  // namespace winrt::SerumReference::implementation
