#if os(iOS)
import SwiftUI
import SerumKit

struct MobileList: View {
    let node: Node
    @ObservedObject var model: AppModel
    @State private var rangeTask: Task<Void, Never>?

    var body: some View {
        let rows = node.props.table("rows") ?? []
        let count = Int(node.props.u64("count") ?? UInt64(rows.count))
        let first = Int(node.props.u64("first") ?? 0)
        let selectedKey = node.props.str("selected") ?? ""
        ScrollView {
            LazyVStack(spacing: 0) {
                ForEach(0..<count, id: \.self) { index in
                    let rowIndex = index - first
                    Group {
                        if rowIndex >= 0 && rowIndex < rows.count {
                            let row = rows[rowIndex]
                            let key = row.str("key") ?? ""
                            let label = row.str("label") ?? key
                            let isSelected = !selectedKey.isEmpty && selectedKey == key
                            Button {
                                model.select(node.id, key: key)
                            } label: {
                                HStack {
                                    Text(label)
                                        .frame(maxWidth: .infinity, alignment: .leading)
                                    if isSelected {
                                        Image(systemName: "checkmark")
                                            .foregroundStyle(.tint)
                                    }
                                }
                                .contentShape(Rectangle())
                            }
                            .accessibilityLabel(label)
                            .accessibilityAddTraits(isSelected ? .isSelected : [])
                        } else {
                            Color.clear.accessibilityHidden(true)
                        }
                    }
                    .frame(minHeight: 44)
                    .onAppear {
                        if count > Int(ProtocolConst.listVirtualizeThreshold) {
                            requestRange(index)
                        }
                    }
                }
            }
        }
        .frame(height: min(CGFloat(max(count, 1)) * 44, 440))
        .accessibilityLabel(node.props.str("label") ?? "")
        .onDisappear { rangeTask?.cancel() }
    }

    private func requestRange(_ index: Int) {
        rangeTask?.cancel()
        rangeTask = Task { @MainActor in
            do { try await Task.sleep(for: .milliseconds(80)) } catch { return }
            model.listRange(node.id, first: UInt64(max(0, index - 5)), visible: 20)
        }
    }
}
#endif
