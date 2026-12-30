import SwiftUI
import AppKit
import SerumKit

typealias CustomViewBuilder = (Node, AppModel) -> AnyView

/// Custom native view registry for the reference app. Missing registrations
/// are refused at startup by CoreSession (naming the platform).
func makeCustomViews() -> [String: CustomViewBuilder] {
    var registry: [String: CustomViewBuilder] = [:]
    registry["reference.status"] = { node, _ in
        AnyView(StatusBadgeView(
            state: node.props.str("state") ?? "ok",
            label: node.props.str("label") ?? "Status",
            detail: node.props.str("detail") ?? ""
        ))
    }
    return registry
}

struct StatusBadgeView: View {
    let state: String
    let label: String
    let detail: String

    private var symbol: String {
        if state == "ok" { return "checkmark.circle.fill" }
        if state == "busy" { return "clock.fill" }
        return "exclamationmark.triangle.fill"
    }

    private var tint: Color {
        if state == "ok" { return .green }
        if state == "busy" { return .orange }
        return .red
    }

    var body: some View {
        HStack(spacing: 6) {
            Image(systemName: symbol).foregroundStyle(tint)
            Text(label).font(.caption)
            if !detail.isEmpty {
                Text(detail).font(.caption).foregroundStyle(.secondary)
            }
        }
        .padding(.horizontal, 10)
        .padding(.vertical, 4)
        .background(Capsule().fill(Color.secondary.opacity(0.12)))
        .accessibilityElement(children: .ignore)
        .accessibilityLabel([label, detail].filter { !$0.isEmpty }.joined(separator: ": "))
    }
}

// MARK: - Root

struct RootView: View {
    @EnvironmentObject var model: AppModel
    let customViews: [String: CustomViewBuilder]
    @Environment(\.colorScheme) private var colorScheme
    @Environment(\.scenePhase) private var scenePhase
    @State private var started = false

    var body: some View {
        Group {
            switch model.state {
            case .starting:
                VStack(spacing: 12) {
                    ProgressView()
                    Text("Starting Serum...").foregroundStyle(.secondary)
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            case .failed(let message):
                StartupErrorView(message: message)
            case .ready:
                if let frame = model.frame {
                    FrameView(frame: frame, customViews: customViews)
                } else {
                    ProgressView().frame(maxWidth: .infinity, maxHeight: .infinity)
                }
            }
        }
        .frame(minWidth: 780, minHeight: 560)
        .overlay(alignment: .top) { BannerView() }
        .sheet(isPresented: $model.showInspector) { InspectorView() }
        .task {
            if !started {
                started = true
                await model.start()
            }
        }
        .onChange(of: colorScheme) { _, newValue in
            model.systemAppearance(newValue == .dark ? "dark" : "light")
        }
        .onChange(of: scenePhase) { _, newPhase in
            if newPhase != .active { model.persistNow() }
        }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)) { _ in
            model.persistNow()
        }
        .onReceive(NotificationCenter.default.publisher(for: NSLocale.currentLocaleDidChangeNotification)) { _ in
            model.systemLocale(Locale.current.identifier)
        }
        .environment(\.locale, Locale(identifier: model.frame?.find("root")?.props.str("locale") ?? Locale.current.identifier))
    }
}

struct StartupErrorView: View {
    let message: String

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(spacing: 8) {
                Image(systemName: "xmark.octagon.fill").foregroundStyle(.red)
                Text("Serum could not start").font(.title2).bold()
            }
            Text(message)
                .font(.body)
                .textSelection(.enabled)
                .accessibilityLabel(message)
            Text("Platform: macos")
                .font(.caption)
                .foregroundStyle(.secondary)
        }
        .padding(28)
        .frame(maxWidth: 640, alignment: .leading)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

struct BannerView: View {
    @EnvironmentObject var model: AppModel

    var body: some View {
        VStack(spacing: 4) {
            if let note = model.notification {
                HStack(spacing: 8) {
                    Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.orange)
                    Text(note).font(.callout)
                    Button("Dismiss") { model.dismissNotification() }
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 8)
                .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 8))
                .accessibilityElement(children: .combine)
                .accessibilityLabel(note)
            }
            if model.busy {
                HStack(spacing: 8) {
                    ProgressView().controlSize(.small)
                    Text("Serum core is busy...").font(.callout)
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 6)
                .background(.regularMaterial, in: Capsule())
                .accessibilityLabel("Serum core is busy")
            }
        }
        .padding(.top, 8)
        .animation(.default, value: model.notification)
    }
}

struct InspectorView: View {
    @EnvironmentObject var model: AppModel

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text("Serum Tree Inspector").font(.title3).bold()
                Spacer()
                Button("Close") { model.showInspector = false }
            }
            ScrollView([.vertical, .horizontal]) {
                Text(model.inspectorJSON)
                    .font(.system(.caption, design: .monospaced))
                    .textSelection(.enabled)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
            .border(Color.secondary.opacity(0.3))
        }
        .padding(16)
        .frame(minWidth: 680, minHeight: 460)
    }
}

// MARK: - Frame

struct FrameView: View {
    @EnvironmentObject var model: AppModel
    let frame: Frame
    let customViews: [String: CustomViewBuilder]

    private func firstNode(_ root: Node, where match: (Node) -> Bool) -> Node? {
        if match(root) { return root }
        for child in root.children {
            if let hit = firstNode(child, where: match) { return hit }
        }
        return nil
    }

    var body: some View {
        let toolbar = frame.root.children.first(where: { $0.kind == .toolbar })
        let dialog = firstNode(frame.root) { $0.kind == .dialog }
        let sheet = firstNode(frame.root) { $0.kind == .sheet }
        VStack(alignment: .leading, spacing: 0) {
            ForEach(frame.root.children, id: \.id) { child in
                if child.kind != .toolbar && child.kind != .menu && child.kind != .dialog && child.kind != .sheet {
                    NodeView(node: child, customViews: customViews)
                }
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .toolbar {
            ToolbarItemGroup(placement: .primaryAction) {
                ForEach(toolbar?.children ?? [], id: \.id) { item in
                    Button(item.props.str("label") ?? "") { model.press(item.id) }
                        .help(item.props.str("label") ?? "")
                        .accessibilityLabel(item.props.str("label") ?? "")
                        .applyShortcut(parseShortcut(item.props.str("shortcut") ?? ""))
                }
            }
        }
        .modifier(AlertPresenter(node: dialog))
        .modifier(SheetPresenter(node: sheet, customViews: customViews))
    }
}

extension View {
    @ViewBuilder
    func applyShortcut(_ shortcut: (KeyEquivalent, EventModifiers)?) -> some View {
        if let shortcut {
            self.keyboardShortcut(shortcut.0, modifiers: shortcut.1)
        } else {
            self
        }
    }
}

struct AlertPresenter: ViewModifier {
    @EnvironmentObject var model: AppModel
    let node: Node?

    func body(content: Content) -> some View {
        content.alert(
            node?.props.str("title") ?? "",
            isPresented: Binding(
                get: { node != nil },
                set: { _ in
                    // The alert is dismissed by the core removing the dialog
                    // node after an action event. Ignore SwiftUI's implicit
                    // dismissal so no dismiss is sent before the action.
                }
            ),
            presenting: node
        ) { dialog in
            let actions = dialog.props.table("actions") ?? []
            ForEach(Array(actions.enumerated()), id: \.offset) { _, action in
                let key = action.str("key") ?? ""
                let roleText = action.str("role") ?? "normal"
                Button(action.str("label") ?? key, role: roleText == "destructive" ? .destructive : nil) {
                    model.dialogAction(dialog.id, key: key)
                }
            }
        } message: { dialog in
            Text(dialog.props.str("message") ?? "")
        }
    }
}

struct SheetPresenter: ViewModifier {
    @EnvironmentObject var model: AppModel
    let node: Node?
    let customViews: [String: CustomViewBuilder]

    func body(content: Content) -> some View {
        content.sheet(
            isPresented: Binding(
                get: { node != nil },
                set: { newValue in
                    if !newValue, let current = node {
                        model.dismissDialog(current.id)
                    }
                }
            )
        ) {
            if let sheet = node {
                VStack(alignment: .leading, spacing: 12) {
                    Text(sheet.props.str("title") ?? "").font(.title2).bold()
                    ForEach(sheet.children, id: \.id) { child in
                        NodeView(node: child, customViews: customViews)
                    }
                    HStack {
                        Spacer()
                        Button("Close") { model.dismissDialog(sheet.id) }
                    }
                }
                .padding(20)
                .frame(minWidth: 380, minHeight: 200, alignment: .topLeading)
            }
        }
    }
}

// MARK: - Node renderer

struct NodeView: View {
    @EnvironmentObject var model: AppModel
    let node: Node
    let customViews: [String: CustomViewBuilder]

    var body: some View {
        switch node.kind {
        case .root:
            NodeView(node: node, customViews: customViews) // root is rendered by FrameView
        case .text:
            textView
        case .button:
            buttonView
        case .textField, .secureField:
            LabeledFieldView(node: node)
        case .toggle:
            toggleView
        case .picker:
            pickerView
        case .list:
            listView
        case .stack:
            StackNodeView(node: node, customViews: customViews)
        case .spacer:
            Spacer(minLength: 0)
        case .scroll:
            ScrollNodeView(node: node, customViews: customViews)
        case .image:
            ImageNodeView(node: node)
        case .progress:
            ProgressNodeView(node: node)
        case .dialog, .sheet, .toolbar, .menu, .toolbarItem, .menuItem:
            EmptyView()
        case .navigation:
            NavigationNodeView(node: node, customViews: customViews)
        case .custom:
            customView
        }
    }

    @ViewBuilder
    private var textView: some View {
        let content = node.props.str("text") ?? ""
        Text(content)
            .font(node.textFont)
            .frame(maxWidth: .infinity, alignment: .leading)
            .textSelection(.enabled)
            .accessibilityLabel(content)
    }

    @ViewBuilder
    private var buttonView: some View {
        let label = node.props.str("label") ?? ""
        Button(action: { model.press(node.id) }) {
            Text(label)
        }
        .modifier(SemanticButtonStyle(
            role: node.props.str("role") ?? "normal",
            emphasis: node.props.str("emphasis") ?? "normal"
        ))
        .disabled(node.props.bool("enabled") == false)
        .applyShortcut(parseShortcut(node.props.str("shortcut") ?? ""))
        .accessibilityLabel(label)
    }

    @ViewBuilder
    private var toggleView: some View {
        let label = node.props.str("label") ?? ""
        let current = model.frame?.find(node.id)?.props.bool("checked") ?? node.props.bool("checked") ?? false
        Toggle(label, isOn: Binding(
            get: { current },
            set: { newValue in model.toggle(node.id, checked: newValue) }
        ))
        .accessibilityLabel(label)
    }

    @ViewBuilder
    private var pickerView: some View {
        let label = node.props.str("label") ?? ""
        let options = node.props.table("options") ?? []
        let selected = node.props.str("selected") ?? ""
        HStack(spacing: 8) {
            Text(label).font(.body).accessibilityHidden(true)
            Picker(label, selection: Binding(
                get: { selected },
                set: { newValue in model.select(node.id, key: newValue) }
            )) {
                ForEach(Array(options.enumerated()), id: \.offset) { _, option in
                    let key = option.str("key") ?? ""
                    Text(option.str("label") ?? key).tag(key)
                }
            }
            .labelsHidden()
            .pickerStyle(.menu)
            .accessibilityLabel(label)
        }
    }

    @ViewBuilder
    private var listView: some View {
        let rows = (node.props.table("rows") ?? []).map { NativeListView.Row($0) }
        let count = node.props.u64("count") ?? UInt64(rows.count)
        let first = node.props.u64("first") ?? 0
        let windowed = count > ProtocolConst.listVirtualizeThreshold
        let height: CGFloat = windowed ? 360 : CGFloat(max(1, rows.count)) * 23 + 6
        NativeListView(
            nodeId: node.id,
            label: node.props.str("label") ?? "List",
            count: count,
            first: first,
            rows: rows,
            selectedKey: node.props.str("selected") ?? "",
            windowed: windowed
        )
        .frame(height: min(height, 360))
        .accessibilityLabel(node.props.str("label") ?? "List")
    }

    @ViewBuilder
    private var customView: some View {
        let name = node.props.str("name") ?? ""
        if let builder = customViews[name] {
            builder(node, model)
        } else {
            // Startup refuses missing registrations; this is a debug fallback only.
            Text("Missing custom view '\(name)' for platform macos")
                .font(.caption)
                .foregroundStyle(.red)
                .accessibilityLabel("Missing custom view \(name)")
        }
    }
}

struct LabeledFieldView: View {
    @EnvironmentObject var model: AppModel
    let node: Node

    var body: some View {
        let label = node.props.str("label") ?? ""
        let secure = node.kind == .secureField
        VStack(alignment: .leading, spacing: 4) {
            Text(label)
                .font(.caption)
                .foregroundStyle(.secondary)
                .accessibilityHidden(true)
            NativeTextFieldView(
                nodeId: node.id,
                label: label,
                placeholder: node.props.str("placeholder"),
                isSecure: secure,
                enabled: node.props.bool("enabled") ?? true,
                tick: model.fieldTick
            )
            .frame(height: 24)
        }
        .frame(minWidth: 280, maxWidth: .infinity, alignment: .leading)
    }
}

struct StackNodeView: View {
    @EnvironmentObject var model: AppModel
    let node: Node
    let customViews: [String: CustomViewBuilder]

    var body: some View {
        let spacing = node.spacingPoints
        let isScreen = node.id.hasPrefix("screen.")
        let horizontal = (node.props.str("direction") ?? "vertical") == "horizontal"
        Group {
            if horizontal {
                HStack(alignment: .center, spacing: spacing) {
                    ForEach(node.children, id: \.id) { child in
                        NodeView(node: child, customViews: customViews)
                    }
                }
            } else {
                VStack(alignment: .leading, spacing: spacing) {
                    ForEach(node.children, id: \.id) { child in
                        NodeView(node: child, customViews: customViews)
                    }
                }
            }
        }
        .frame(maxWidth: isScreen ? .infinity : nil, alignment: .leading)
        .padding(isScreen ? 16 : 0)
    }
}

struct ScrollNodeView: View {
    let node: Node
    let customViews: [String: CustomViewBuilder]

    var body: some View {
        let axis = node.props.str("axis") ?? "vertical"
        let axes: Axis.Set = axis == "horizontal" ? .horizontal : (axis == "both" ? [.horizontal, .vertical] : .vertical)
        ScrollView(axes, showsIndicators: true) {
            ForEach(node.children, id: \.id) { child in
                NodeView(node: child, customViews: customViews)
            }
        }
    }
}

struct ImageNodeView: View {
    let node: Node

    var body: some View {
        let asset = node.props.str("asset") ?? ""
        let alt = node.props.str("alt") ?? ""
        let size = node.props.str("size") ?? "medium"
        let side: CGFloat = size == "small" ? 32 : (size == "large" ? 128 : 64)
        Group {
            if let image = NSImage(named: asset) {
                Image(nsImage: image)
                    .resizable()
                    .interpolation(.high)
                    .scaledToFit()
            } else {
                ZStack {
                    RoundedRectangle(cornerRadius: 6).fill(Color.secondary.opacity(0.12))
                    Image(systemName: "photo").foregroundStyle(.secondary)
                }
            }
        }
        .frame(width: size == "fill" ? nil : side, height: side)
        .frame(maxWidth: size == "fill" ? .infinity : nil, alignment: .leading)
        .accessibilityLabel(alt)
    }
}

struct ProgressNodeView: View {
    let node: Node

    var body: some View {
        let label = node.props.str("label") ?? ""
        if node.props.bool("indeterminate") ?? false {
            ProgressView()
                .progressViewStyle(.linear)
                .accessibilityLabel(label)
        } else {
            let value = node.props.u64("value") ?? 0
            ProgressView(value: Double(value), total: 100)
                .progressViewStyle(.linear)
                .accessibilityLabel(label)
                .accessibilityValue("\(value) percent")
        }
    }
}

struct NavigationNodeView: View {
    @EnvironmentObject var model: AppModel
    let node: Node
    let customViews: [String: CustomViewBuilder]

    var body: some View {
        let items = node.props.table("items") ?? []
        let path = node.props.strs("path") ?? []
        let current = path.first ?? ""
        NavigationSplitView {
            List(selection: Binding<String?>(
                get: { current.isEmpty ? nil : current },
                set: { newValue in
                    if let key = newValue {
                        model.select(node.id, key: key)
                    }
                }
            )) {
                ForEach(Array(items.enumerated()), id: \.offset) { _, item in
                    let key = item.str("key") ?? ""
                    let label = item.str("label") ?? key
                    Text(label)
                        .tag(key)
                        .accessibilityLabel(label)
                }
            }
            .navigationSplitViewColumnWidth(min: 190, ideal: 210, max: 260)
            .accessibilityLabel("Sections")
        } detail: {
            ScrollView(.vertical) {
                VStack(alignment: .leading, spacing: 0) {
                    ForEach(node.children, id: \.id) { child in
                        NodeView(node: child, customViews: customViews)
                    }
                }
                .frame(maxWidth: .infinity, alignment: .leading)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
    }
}
