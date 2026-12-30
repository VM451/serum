#if os(iOS)
import SwiftUI
import UIKit
import SerumKit

struct NativeField: UIViewRepresentable {
    let node: Node
    @ObservedObject var model: AppModel

    func makeCoordinator() -> Coordinator { Coordinator(node: node, model: model) }

    func makeUIView(context: Context) -> UITextField {
        let field = UITextField()
        field.borderStyle = .roundedRect
        field.delegate = context.coordinator
        field.addTarget(context.coordinator, action: #selector(Coordinator.changed(_:)), for: .editingChanged)
        return field
    }

    func updateUIView(_ field: UITextField, context: Context) {
        context.coordinator.node = node
        field.accessibilityLabel = node.props.str("label")
        field.placeholder = node.props.str("placeholder")
        field.isEnabled = node.props.bool("enabled") ?? true
        field.isSecureTextEntry = node.kind == .secureField
        let fieldState = model.fieldModel(node.id)
        if field.markedTextRange == nil && !fieldState.composing {
            if field.text != fieldState.text { field.text = fieldState.text }
        }
    }

    @MainActor
    final class Coordinator: NSObject, UITextFieldDelegate {
        var node: Node
        let model: AppModel
        var composing = false

        init(node: Node, model: AppModel) {
            self.node = node
            self.model = model
        }

        @objc func changed(_ field: UITextField) {
            let value = field.text ?? ""
            if field.markedTextRange != nil {
                if !composing {
                    composing = true
                    model.fieldBeganComposition(node.id)
                }
                model.userEditedField(node.id, text: value)
            } else if composing {
                composing = false
                model.fieldEndedComposition(node.id, finalText: value)
            } else {
                model.userEditedField(node.id, text: value)
            }
        }

        func textFieldDidBeginEditing(_ textField: UITextField) {
            model.focus(node.id)
        }

        func textFieldDidEndEditing(_ textField: UITextField) {
            if composing {
                composing = false
                model.fieldEndedComposition(node.id, finalText: textField.text)
            }
        }

        func textFieldShouldReturn(_ textField: UITextField) -> Bool {
            model.submitField(node.id)
            return true
        }
    }
}
#endif
