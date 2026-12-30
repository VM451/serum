import SwiftUI
import AppKit
import SerumKit

@main
struct SerumReferenceApp: App {
    @StateObject private var model: AppModel
    private let customViews: [String: CustomViewBuilder]

    init() {
        let views = makeCustomViews()
        customViews = views
        let appearance = UserDefaults.standard.string(forKey: "AppleInterfaceStyle")?.lowercased() == "dark" ? "dark" : "light"
        let workspace = NSWorkspace.shared
        let host = HostInfo(
            platform: "macos",
            locale: Locale.current.identifier,
            appearance: appearance,
            textScale: 100,
            reduceMotion: workspace.accessibilityDisplayShouldReduceMotion,
            highContrast: workspace.accessibilityDisplayShouldIncreaseContrast
        )
        let registry: EffectRegistry
        do {
            registry = try makePlatformRegistry()
        } catch {
            fatalError("Serum reference: could not register platform effects: \(error)")
        }
        _model = StateObject(wrappedValue: AppModel(
            host: host,
            registry: registry,
            customViews: Set(views.keys),
            snapshotStore: FileSnapshotStore.defaultStore()
        ))
    }

    var body: some Scene {
        WindowGroup("Serum Reference") {
            RootView(customViews: customViews)
                .environmentObject(model)
        }
        .defaultSize(width: 940, height: 660)
        .commands {
            SerumCommands(
                model: model,
                menuNode: model.frame?.find("menu")
            )
        }
    }
}

/// Native menu bar commands built from the frame's Menu/MenuItem nodes, plus
/// debug-only host commands (tree inspector and trap injection).
struct SerumCommands: Commands {
    @ObservedObject var model: AppModel
    let menuNode: Node?

    var body: some Commands {
        CommandGroup(after: .appInfo) {
            ForEach(Array((menuNode?.children ?? []).enumerated()), id: \.offset) { _, item in
                let label = item.props.str("label") ?? ""
                Button(label) { model.press(item.id) }
                    .applyShortcut(parseShortcut(item.props.str("shortcut") ?? ""))
            }
        }
        CommandMenu("Debug") {
            Button("Print Tree JSON") {
                Task { await model.dumpTree() }
            }
            .keyboardShortcut("j", modifiers: [.command, .shift])
            Button("Simulate Core Trap") {
                model.injectTrap()
            }
            .keyboardShortcut("t", modifiers: [.command, .shift])
        }
    }
}
