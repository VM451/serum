#if os(iOS)
import SwiftUI
import SerumKit

public struct SerumMobileView: View {
    @State private var viewModel: ReferenceViewModel
    @Environment(\.scenePhase) private var scenePhase
    @Environment(\.colorScheme) private var colorScheme
    @Environment(\.locale) private var locale

    public init() throws {
        let model = try ReferenceViewModel()
        _viewModel = State(wrappedValue: model)
    }

    public var body: some View {
        MobileRoot(model: viewModel.core)
            .task { await viewModel.core.start() }
            .onChange(of: scenePhase) { _, phase in
                if phase == .background { viewModel.core.persistNow() }
                if phase == .active { viewModel.core.submit(.lifecycle("resume")) }
            }
            .onChange(of: colorScheme) { _, value in
                viewModel.core.systemAppearance(value == .dark ? "dark" : "light")
            }
            .onChange(of: locale) { _, value in
                viewModel.core.systemLocale(value.identifier)
            }
    }
}

private struct MobileRoot: View {
    @ObservedObject var model: AppModel

    var body: some View {
        Group {
            switch model.state {
            case .starting:
                ProgressView()
            case .failed(let message):
                ContentUnavailableView("Unable to start", systemImage: "exclamationmark.triangle", description: Text(message))
            case .ready:
                if let frame = model.frame {
                    MobileFrame(frame: frame, model: model)
                }
            }
        }
    }
}

private struct MobileFrame: View {
    let frame: Frame
    @ObservedObject var model: AppModel

    private func firstNode(_ root: Node, where match: (Node) -> Bool) -> Node? {
        if match(root) { return root }
        for child in root.children {
            if let hit = firstNode(child, where: match) { return hit }
        }
        return nil
    }

    var body: some View {
        let toolbar = frame.root.children.first { $0.kind == .toolbar }
        let toolbarItems = toolbar?.children ?? []
        let menu = frame.root.children.first { $0.kind == .menu }
        let dialog = firstNode(frame.root) { $0.kind == .dialog }
        let sheet = firstNode(frame.root) { $0.kind == .sheet }
        NavigationStack {
            VStack(alignment: .leading, spacing: 0) {
                ForEach(frame.root.children.filter { ![.toolbar, .menu, .dialog, .sheet].contains($0.kind) }, id: \.id) { child in
                    MobileNode(node: child, model: model)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
            .toolbar {
                if !toolbarItems.isEmpty {
                    ToolbarItemGroup(placement: .primaryAction) {
                        ForEach(toolbarItems, id: \.id) { item in
                            let label = item.props.str("label") ?? ""
                            Button(label) { model.press(item.id) }
                                .disabled(item.props.bool("enabled") == false)
                                .accessibilityLabel(label)
                        }
                    }
                }
                if !toolbarItems.isEmpty, menu != nil {
                    ToolbarSpacer(.fixed, placement: .primaryAction)
                }
                if let menu {
                    ToolbarItem(placement: .primaryAction) {
                        Menu("Actions", systemImage: "ellipsis.circle") {
                            ForEach(menu.children, id: \.id) { item in
                                let label = item.props.str("label") ?? ""
                                Button(label) { model.press(item.id) }
                                    .disabled(item.props.bool("enabled") == false)
                                    .accessibilityLabel(label)
                            }
                        }
                    }
                }
            }
            .alert(dialog?.props.str("title") ?? "", isPresented: Binding(
                get: { dialog != nil },
                set: { _ in }
            ), presenting: dialog) { dialog in
                ForEach(Array((dialog.props.table("actions") ?? []).enumerated()), id: \.offset) { _, action in
                    let key = action.str("key") ?? ""
                    Button(action.str("label") ?? key, role: action.str("role") == "destructive" ? .destructive : nil) {
                        model.dialogAction(dialog.id, key: key)
                    }
                }
            } message: { dialog in
                Text(dialog.props.str("message") ?? "")
            }
            .sheet(isPresented: Binding(
                get: { sheet != nil },
                set: { if !$0, let sheet { model.dismissDialog(sheet.id) } }
            )) {
                if let sheet {
                    NavigationStack {
                        ScrollView {
                            VStack(alignment: .leading, spacing: 12) {
                                ForEach(sheet.children, id: \.id) { child in
                                    MobileNode(node: child, model: model)
                                }
                            }
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .padding()
                        }
                        .navigationTitle(sheet.props.str("title") ?? "")
                        .toolbar {
                            ToolbarItem(placement: .cancellationAction) {
                                Button("Close", systemImage: "xmark") { model.dismissDialog(sheet.id) }
                            }
                        }
                    }
                }
            }
            .overlay(alignment: .top) {
                VStack(spacing: 8) {
                    if let note = model.notification {
                        HStack(spacing: 12) {
                            Image(systemName: "exclamationmark.triangle.fill")
                                .foregroundStyle(.orange)
                            Text(note)
                                .font(.callout)
                                .frame(maxWidth: .infinity, alignment: .leading)
                            Button("Dismiss") { model.dismissNotification() }
                                .buttonStyle(.glass)
                                .buttonBorderShape(.capsule)
                                .controlSize(.large)
                        }
                        .padding(.horizontal, 14)
                        .padding(.vertical, 10)
                        .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 16))
                        .padding(.horizontal)
                        .accessibilityElement(children: .contain)
                        .accessibilityLabel(note)
                    }
                    if model.busy {
                        ProgressView()
                            .padding(8)
                            .background(.regularMaterial, in: Circle())
                            .accessibilityLabel("Serum core is busy")
                    }
                }
                .padding(.top, 8)
            }
        }
    }
}
#endif
