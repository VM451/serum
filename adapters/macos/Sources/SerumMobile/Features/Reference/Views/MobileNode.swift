#if os(iOS)
import SwiftUI
import UIKit
import SerumKit

struct MobileNode: View {
    let node: Node
    @ObservedObject var model: AppModel

    var body: some View {
        switch node.kind {
        case .root:
            children
        case .text:
            let content = node.props.str("text") ?? ""
            Text(content)
                .font(textFont)
                .frame(maxWidth: .infinity, alignment: .leading)
                .textSelection(.enabled)
                .accessibilityLabel(content)
        case .button:
            actionButton
        case .textField, .secureField:
            let label = node.props.str("label") ?? ""
            VStack(alignment: .leading, spacing: 4) {
                Text(label)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .accessibilityHidden(true)
                NativeField(node: node, model: model)
                    .frame(minHeight: 44)
            }
        case .toggle:
            Toggle(node.props.str("label") ?? "", isOn: Binding(
                get: { node.props.bool("checked") ?? false },
                set: { model.toggle(node.id, checked: $0) }
            ))
        case .picker:
            Picker(node.props.str("label") ?? "", selection: Binding(
                get: { node.props.str("selected") ?? "" },
                set: { model.select(node.id, key: $0) }
            )) {
                ForEach(Array((node.props.table("options") ?? []).enumerated()), id: \.offset) { _, item in
                    let key = item.str("key") ?? ""
                    Text(item.str("label") ?? key).tag(key)
                }
            }
        case .list:
            MobileList(node: node, model: model)
        case .stack:
            stackView
        case .spacer:
            Spacer(minLength: 0)
        case .scroll:
            let axis = node.props.str("axis") ?? "vertical"
            let axes: Axis.Set = axis == "horizontal" ? .horizontal : (axis == "both" ? [.horizontal, .vertical] : .vertical)
            ScrollView(axes) { children }
        case .image:
            imageView
        case .progress:
            if node.props.bool("indeterminate") ?? false {
                ProgressView(node.props.str("label") ?? "")
            } else {
                ProgressView(node.props.str("label") ?? "", value: Double(node.props.u64("value") ?? 0), total: 100)
            }
        case .navigation:
            navigation
        case .custom:
            customView
        case .toolbar, .toolbarItem, .menu, .menuItem, .dialog, .sheet:
            EmptyView()
        }
    }

    private var children: some View {
        ForEach(node.children, id: \.id) { child in
            MobileNode(node: child, model: model)
        }
    }

    @ViewBuilder
    private var stackView: some View {
        let isScreen = node.id.hasPrefix("screen.")
        Group {
            if node.props.str("direction") == "horizontal" {
                HStack(alignment: .center, spacing: spacing) { children }
            } else {
                VStack(alignment: .leading, spacing: spacing) { children }
            }
        }
        .frame(maxWidth: isScreen ? .infinity : nil, alignment: .leading)
        .padding(isScreen ? 16 : 0)
    }

    @ViewBuilder
    private var imageView: some View {
        let asset = node.props.str("asset") ?? ""
        let alt = node.props.str("alt") ?? ""
        let size = node.props.str("size") ?? "medium"
        let side: CGFloat = size == "small" ? 32 : (size == "large" ? 128 : 64)
        Group {
            if let image = UIImage(named: asset) {
                Image(uiImage: image)
                    .resizable()
                    .scaledToFit()
            } else {
                Image(systemName: "photo")
                    .foregroundStyle(.secondary)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .background(Color.secondary.opacity(0.12), in: RoundedRectangle(cornerRadius: 8))
            }
        }
        .frame(width: size == "fill" ? nil : side, height: side)
        .frame(maxWidth: size == "fill" ? .infinity : nil, alignment: .leading)
        .accessibilityLabel(alt)
    }

    @ViewBuilder
    private var customView: some View {
        let name = node.props.str("name") ?? ""
        if name == "reference.status" {
            let state = node.props.str("state") ?? "ok"
            let label = node.props.str("label") ?? "Status"
            let detail = node.props.str("detail") ?? ""
            let symbol = state == "ok" ? "checkmark.circle.fill" : (state == "busy" ? "clock.fill" : "exclamationmark.triangle.fill")
            let tint: Color = state == "ok" ? .green : (state == "busy" ? .orange : .red)
            HStack(spacing: 6) {
                Image(systemName: symbol).foregroundStyle(tint)
                Text(label).font(.caption)
                if !detail.isEmpty {
                    Text(detail).font(.caption).foregroundStyle(.secondary)
                }
            }
            .accessibilityElement(children: .ignore)
            .accessibilityLabel([label, detail].filter { !$0.isEmpty }.joined(separator: ": "))
        } else {
            Text("Unsupported custom view: \(name)")
                .font(.caption)
                .foregroundStyle(.red)
        }
    }

    @ViewBuilder
    private var actionButton: some View {
        let role = node.props.str("role") ?? "normal"
        let label = node.props.str("label") ?? ""
        let disabled = node.props.bool("enabled") == false
        if role == "primary" {
            Button(label) { model.press(node.id) }
                .buttonStyle(.glassProminent)
                .buttonBorderShape(.capsule)
                .controlSize(.large)
                .disabled(disabled)
                .accessibilityLabel(label)
        } else if role == "destructive" {
            Button(label, role: .destructive) { model.press(node.id) }
                .buttonStyle(.glassProminent)
                .buttonBorderShape(.capsule)
                .controlSize(.large)
                .tint(.red)
                .disabled(disabled)
                .accessibilityLabel(label)
        } else {
            Button(label) { model.press(node.id) }
                .buttonStyle(.glass)
                .buttonBorderShape(.capsule)
                .controlSize(.large)
                .disabled(disabled)
                .accessibilityLabel(label)
        }
    }

    private var navigation: some View {
        VStack(alignment: .leading, spacing: 0) {
            Picker("Section", selection: Binding(
                get: { node.props.strs("path")?.first ?? "" },
                set: { model.select(node.id, key: $0) }
            )) {
                ForEach(Array((node.props.table("items") ?? []).enumerated()), id: \.offset) { _, item in
                    let key = item.str("key") ?? ""
                    Text(item.str("label") ?? key).tag(key)
                }
            }
            .pickerStyle(.menu)
            .padding(.horizontal)
            .padding(.vertical, 8)
            ScrollView {
                VStack(alignment: .leading, spacing: 12) { children }
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
    }

    private var spacing: CGFloat {
        guard let step = node.props.u64("spacing") else { return 8 }
        let steps: [CGFloat] = [0, 4, 8, 12, 16, 24, 32]
        return steps[Int(min(step, 6))]
    }

    private var textFont: Font {
        switch node.props.str("style") {
        case "title": .title
        case "subtitle": .title2
        case "headline": .headline
        case "caption": .caption
        case "mono": .system(.body, design: .monospaced)
        default: .body
        }
    }
}
#endif
