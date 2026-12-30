import SwiftUI
import AppKit
import SerumKit

// MARK: - Native text field (AppKit NSTextField/NSSecureTextField) with IME guard

/// AppKit-backed text field. The host owns the text while the user types or
/// composes (IME marked text). Changes go to the core with a revision; the core
/// overwrites text only by raising the revision and never during composition.
struct NativeTextFieldView: NSViewRepresentable {
    @EnvironmentObject var model: AppModel
    let nodeId: String
    let label: String
    let placeholder: String?
    let isSecure: Bool
    let enabled: Bool
    let tick: UInt64

    func makeCoordinator() -> Coordinator {
        Coordinator(model: model, nodeId: nodeId)
    }

    func makeNSView(context: Context) -> NSTextField {
        let field: NSTextField = isSecure ? NSSecureTextField() : NSTextField()
        field.delegate = context.coordinator
        field.isBezeled = true
        field.bezelStyle = .roundedBezel
        field.usesSingleLineMode = true
        field.lineBreakMode = .byTruncatingTail
        field.placeholderString = placeholder
        field.isEnabled = enabled
        field.target = context.coordinator
        field.action = #selector(Coordinator.submitAction(_:))
        field.controlSize = .regular
        field.font = .systemFont(ofSize: NSFont.systemFontSize)
        field.setAccessibilityLabel(label)
        field.stringValue = model.fieldModel(nodeId).text
        context.coordinator.field = field
        return field
    }

    func updateNSView(_ nsView: NSTextField, context: Context) {
        context.coordinator.model = model
        context.coordinator.nodeId = nodeId
        nsView.isEnabled = enabled
        nsView.placeholderString = placeholder
        nsView.setAccessibilityLabel(label)
        let fieldState = model.fieldModel(nodeId)
        // Never replace text during IME composition; only adopt core text when
        // the model says the native value is stale.
        if !fieldState.composing && nsView.stringValue != fieldState.text {
            nsView.stringValue = fieldState.text
        }
        _ = tick
    }

    @MainActor
    final class Coordinator: NSObject, NSTextFieldDelegate {
        var model: AppModel
        var nodeId: String
        weak var field: NSTextField?

        init(model: AppModel, nodeId: String) {
            self.model = model
            self.nodeId = nodeId
        }

        private var markedTextActive: Bool {
            guard let editor = field?.currentEditor() as? NSTextView else { return false }
            return editor.hasMarkedText()
        }

        func controlTextDidBeginEditing(_ obj: Notification) {
            model.focus(nodeId)
        }

        func controlTextDidChange(_ obj: Notification) {
            guard let field else { return }
            if markedTextActive {
                // Marked (composing) text: keep it local; emit nothing yet.
                model.fieldBeganComposition(nodeId)
                model.userEditedField(nodeId, text: field.stringValue)
            } else if model.fieldModel(nodeId).composing {
                // Marked text was committed or cancelled without an extra change.
                model.fieldEndedComposition(nodeId, finalText: field.stringValue)
            } else {
                model.userEditedField(nodeId, text: field.stringValue)
            }
        }

        func controlTextDidEndEditing(_ obj: Notification) {
            guard let field else { return }
            if model.fieldModel(nodeId).composing {
                model.fieldEndedComposition(nodeId, finalText: field.stringValue)
            }
        }

        @objc func submitAction(_ sender: Any?) {
            model.submitField(nodeId)
        }
    }
}

// MARK: - Native list (AppKit NSTableView) with windowed rows

/// AppKit table view. For lists above 200 rows the core sends only a visible
/// window plus overscan; scrolling never waits on the core. The table renders
/// the window quickly; when the visible range leaves the window it sends a
/// `range` event, and selection is sent by stable key.
struct NativeListView: NSViewRepresentable {
    @EnvironmentObject var model: AppModel
    let nodeId: String
    let label: String
    let count: UInt64
    let first: UInt64
    let rows: [Row]
    let selectedKey: String
    let windowed: Bool

    struct Row: Equatable {
        let key: String
        let label: String
    }

    func makeCoordinator() -> Coordinator {
        Coordinator(model: model)
    }

    func makeNSView(context: Context) -> NSScrollView {
        let scroll = NSScrollView()
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = false
        scroll.borderType = .bezelBorder
        scroll.drawsBackground = true

        let table = NSTableView()
        table.usesAutomaticRowHeights = false
        table.rowHeight = 22
        table.intercellSpacing = NSSize(width: 0, height: 1)
        table.allowsMultipleSelection = false
        table.allowsEmptySelection = true
        table.headerView = nil
        table.columnAutoresizingStyle = .uniformColumnAutoresizingStyle
        let column = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("row"))
        column.resizingMask = .autoresizingMask
        column.width = 220
        table.addTableColumn(column)
        table.delegate = context.coordinator
        table.dataSource = context.coordinator
        table.target = context.coordinator
        table.action = #selector(Coordinator.selectionAction(_:))
        table.setAccessibilityLabel(label)
        scroll.documentView = table

        context.coordinator.table = table
        context.coordinator.scroll = scroll
        context.coordinator.observeScrolling(scroll)
        context.coordinator.apply(
            nodeId: nodeId, label: label, count: count, first: first,
            rows: rows.map { Row(key: $0.key, label: $0.label) }, selectedKey: selectedKey, windowed: windowed
        )
        return scroll
    }

    func updateNSView(_ nsView: NSScrollView, context: Context) {
        context.coordinator.model = model
        context.coordinator.apply(
            nodeId: nodeId, label: label, count: count, first: first,
            rows: rows.map { Row(key: $0.key, label: $0.label) }, selectedKey: selectedKey, windowed: windowed
        )
    }

    @MainActor
    final class Coordinator: NSObject, NSTableViewDataSource, NSTableViewDelegate {
        var model: AppModel
        weak var table: NSTableView?
        weak var scroll: NSScrollView?
        private(set) var nodeId: String = ""
        private(set) var count: UInt64 = 0
        private(set) var first: UInt64 = 0
        private(set) var rows: [Row] = []
        private(set) var selectedKey: String = ""
        private(set) var windowed = false
        private var scrollObserver: NSObjectProtocol?
        private var suppressSelection = false
        private var programmaticScroll = false

        init(model: AppModel) {
            self.model = model
        }

        deinit {
            if let observer = scrollObserver {
                NotificationCenter.default.removeObserver(observer)
            }
        }

        func observeScrolling(_ scrollView: NSScrollView) {
            scrollView.contentView.postsBoundsChangedNotifications = true
            scrollObserver = NotificationCenter.default.addObserver(
                forName: NSView.boundsDidChangeNotification,
                object: scrollView.contentView,
                queue: .main
            ) { [weak self] _ in
                Task { @MainActor in self?.visibleRangeChanged() }
            }
        }

        func apply(nodeId: String, label: String, count: UInt64, first newFirst: UInt64, rows newRows: [Row], selectedKey newSelected: String, windowed newWindowed: Bool) {
            guard let table else { return }
            let oldFirst = first
            let oldRows = rows
            let oldSelected = selectedKey
            let changed = newRows != rows || newFirst != first || newSelected != selectedKey || newWindowed != windowed || count != newRows.count && newWindowed == false
            table.setAccessibilityLabel(label)

            // Keep the same absolute top row visible when the core window shifts.
            var anchorAbsTop: UInt64? = nil
            if newWindowed && windowed && newFirst != oldFirst && !oldRows.isEmpty, let scroll {
                let range = table.rows(in: scroll.contentView.bounds)
                if range.length > 0 {
                    anchorAbsTop = oldFirst + UInt64(range.location)
                }
            }

            self.nodeId = nodeId
            self.count = count
            self.first = newFirst
            self.rows = newRows
            self.selectedKey = newSelected
            self.windowed = newWindowed

            guard changed else { return }
            suppressSelection = true
            table.reloadData()
            if !newSelected.isEmpty, let idx = newRows.firstIndex(where: { $0.key == newSelected }) {
                table.selectRowIndexes(IndexSet(integer: idx), byExtendingSelection: false)
            } else {
                table.deselectAll(nil)
            }
            suppressSelection = false

            if let absTop = anchorAbsTop, let scroll, newFirst <= absTop {
                let newIndex = Int(absTop - newFirst)
                if newIndex >= 0 && newIndex < newRows.count && newFirst != oldFirst {
                    programmaticScroll = true
                    let y = table.rect(ofRow: newIndex).origin.y
                    scroll.contentView.scroll(to: NSPoint(x: 0, y: max(0, y)))
                    scroll.reflectScrolledClipView(scroll.contentView)
                    programmaticScroll = false
                }
            }
        }

        func numberOfRows(in tableView: NSTableView) -> Int {
            rows.count
        }

        func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row: Int) -> NSView? {
            guard row >= 0, row < rows.count else { return nil }
            let identifier = NSUserInterfaceItemIdentifier("SerumRowCell")
            let cell: NSTableCellView
            if let reused = tableView.makeView(withIdentifier: identifier, owner: nil) as? NSTableCellView {
                cell = reused
            } else {
                cell = NSTableCellView()
                cell.identifier = identifier
                let textField = NSTextField(labelWithString: "")
                textField.translatesAutoresizingMaskIntoConstraints = false
                textField.lineBreakMode = .byTruncatingTail
                cell.addSubview(textField)
                cell.textField = textField
                NSLayoutConstraint.activate([
                    textField.leadingAnchor.constraint(equalTo: cell.leadingAnchor, constant: 6),
                    textField.trailingAnchor.constraint(equalTo: cell.trailingAnchor, constant: -6),
                    textField.centerYAnchor.constraint(equalTo: cell.centerYAnchor),
                ])
            }
            let item = rows[row]
            cell.textField?.stringValue = item.label
            cell.textField?.setAccessibilityLabel(item.label)
            cell.setAccessibilityLabel(item.label)
            return cell
        }

        @objc func selectionAction(_ sender: Any?) {
            selectionDidChange()
        }

        func tableViewSelectionDidChange(_ notification: Notification) {
            selectionDidChange()
        }

        private func selectionDidChange() {
            guard !suppressSelection, let table else { return }
            let row = table.selectedRow
            guard row >= 0, row < rows.count else { return }
            let key = rows[row].key
            if key != selectedKey {
                model.select(nodeId, key: key)
            }
        }

        /// Host-owned scrolling: ask the core for a new window only when the
        /// visible rows leave the window the core already sent.
        func visibleRangeChanged() {
            guard windowed, !programmaticScroll, !rows.isEmpty, let table, let scroll else { return }
            let range = table.rows(in: scroll.contentView.bounds)
            guard range.length > 0, range.location >= 0 else { return }
            let absFirst = first + UInt64(range.location)
            let visibleCount = UInt64(range.length)
            let windowStart = first
            let windowEnd = first + UInt64(rows.count)
            if absFirst < windowStart || absFirst + visibleCount > windowEnd {
                let clamped = count > 0 ? min(absFirst, count - 1) : 0
                model.listRange(nodeId, first: clamped, visible: visibleCount)
            }
        }
    }
}

extension NativeListView.Row {
    init(_ props: Props) {
        self.key = props.str("key") ?? ""
        self.label = props.str("label") ?? self.key
    }
}

// MARK: - Shortcut mapping

/// Maps protocol shortcuts ("CmdOrCtrl+1", "CmdOrCtrl+Shift+A") to SwiftUI
/// key equivalents. CmdOrCtrl maps to Command on macOS (Control on Windows).
func parseShortcut(_ text: String) -> (KeyEquivalent, EventModifiers)? {
    if text.trimmingCharacters(in: .whitespaces).isEmpty { return nil }
    let parts = text.split(separator: "+").map { String($0).trimmingCharacters(in: .whitespaces) }
    guard !parts.isEmpty else { return nil }
    var modifiers: EventModifiers = []
    var keyToken: String? = nil
    for part in parts {
        switch part.lowercased() {
        case "cmdorctrl", "cmd", "command", "meta": modifiers.insert(.command)
        case "ctrl", "control": modifiers.insert(.control)
        case "shift": modifiers.insert(.shift)
        case "alt", "option", "opt": modifiers.insert(.option)
        default: keyToken = part
        }
    }
    guard let token = keyToken?.lowercased() else { return nil }
    switch token {
    case "return", "enter": return (.return, modifiers)
    case "escape", "esc": return (.escape, modifiers)
    case "space": return (.space, modifiers)
    case "tab": return (.tab, modifiers)
    case "delete", "backspace": return (.delete, modifiers)
    default:
        guard let first = token.first else { return nil }
        return (KeyEquivalent(first), modifiers)
    }
}

// MARK: - Semantic style tokens

extension Node {
    /// Semantic spacing steps 0...6 (points).
    var spacingPoints: CGFloat? {
        guard let step = props.u64("spacing") else { return nil }
        let steps: [CGFloat] = [0, 4, 8, 12, 16, 24, 32]
        return steps[Int(min(step, 6))]
    }

    /// Semantic text styles only; the system applies font and color.
    var textFont: Font {
        switch props.str("style") {
        case "title": return .largeTitle
        case "subtitle": return .title2
        case "headline": return .headline
        case "caption": return .caption
        case "mono": return .system(.body, design: .monospaced)
        default: return .body
        }
    }
}

/// Maps semantic button role/emphasis to native system button styles.
struct SemanticButtonStyle: ViewModifier {
    let role: String
    let emphasis: String

    @ViewBuilder
    func body(content: Content) -> some View {
        if role == "destructive" {
            content.buttonStyle(.borderedProminent).tint(.red)
        } else if role == "primary" {
            content.buttonStyle(.borderedProminent)
        } else if emphasis == "quiet" {
            content.buttonStyle(.plain)
        } else {
            content.buttonStyle(.bordered)
        }
    }
}
