import Foundation

/// Host-side compact JSON dump of a decoded frame (debugging aid). Secret
/// effect values are always redacted; the core inspector (`serum_inspect`)
/// provides the same guarantee for the current screen tree.
public extension Frame {
    func jsonDump() -> String {
        var out = "{"
        out += "\"version\":\(version),"
        out += "\"sequence\":\(sequence),"
        out += "\"root\":" + root.jsonDump()
        out += ",\"effects\":["
        for (i, effect) in effects.enumerated() {
            if i > 0 { out += "," }
            out += effect.jsonDump()
        }
        out += "]}"
        return out
    }
}

public extension Node {
    func jsonDump() -> String {
        var out = "{\"id\":\(jsonQuote(id)),\"kind\":\(jsonQuote(kindName)),\"props\":\(props.jsonDump(redactValue: false)),\"children\":["
        for (i, child) in children.enumerated() {
            if i > 0 { out += "," }
            out += child.jsonDump()
        }
        out += "],\"events\":["
        for (i, ev) in events.enumerated() {
            if i > 0 { out += "," }
            out += jsonQuote(ev.jsonName)
        }
        out += "]}"
        return out
    }

    var kindName: String {
        switch kind {
        case .root: return "root"
        case .text: return "text"
        case .button: return "button"
        case .textField: return "textField"
        case .secureField: return "secureField"
        case .toggle: return "toggle"
        case .picker: return "picker"
        case .list: return "list"
        case .stack: return "stack"
        case .spacer: return "spacer"
        case .scroll: return "scroll"
        case .image: return "image"
        case .progress: return "progress"
        case .dialog: return "dialog"
        case .sheet: return "sheet"
        case .toolbar: return "toolbar"
        case .toolbarItem: return "toolbarItem"
        case .menu: return "menu"
        case .menuItem: return "menuItem"
        case .navigation: return "navigation"
        case .custom: return "custom"
        }
    }
}

public extension EventKind {
    var jsonName: String {
        switch self {
        case .press: return "press"
        case .change: return "change"
        case .submit: return "submit"
        case .focus: return "focus"
        case .select: return "select"
        case .range: return "range"
        case .dismiss: return "dismiss"
        case .action: return "action"
        case .back: return "back"
        case .lifecycle: return "lifecycle"
        case .effectResult: return "effect_result"
        case .debugTrap: return "debug_trap"
        }
    }
}

public extension Effect {
    func jsonDump() -> String {
        let redact = BinaryCodec.isSecretEffectKind(kind)
        var out = "{\"request_id\":\(requestId),\"kind\":\(jsonQuote(kind)),\"timeout_ms\":\(timeoutMs),\"scope\":\(jsonQuote(scope)),"
        out += "\"payload\":\(payload.jsonDump(redactValue: redact))}"
        return out
    }
}

public extension Props {
    func jsonDump(redactValue: Bool) -> String {
        var out = "{"
        for (i, key) in values.keys.sorted().enumerated() {
            if i > 0 { out += "," }
            out += jsonQuote(key) + ":"
            if redactValue && key == "value" {
                out += jsonQuote("<redacted>")
            } else {
                out += values[key]!.jsonDump()
            }
        }
        out += "}"
        return out
    }
}

public extension PropValue {
    func jsonDump() -> String {
        switch self {
        case .bool(let b): return b ? "true" : "false"
        case .u64(let n): return "\(n)"
        case .i64(let n): return "\(n)"
        case .str(let s): return jsonQuote(s)
        case .bytes(let b): return jsonQuote("hex:" + b.map { String(format: "%02x", $0) }.joined())
        case .strList(let xs): return "[" + xs.map(jsonQuote).joined(separator: ",") + "]"
        case .u64List(let xs): return "[" + xs.map { "\($0)" }.joined(separator: ",") + "]"
        case .table(let rows): return "[" + rows.map { $0.jsonDump(redactValue: false) }.joined(separator: ",") + "]"
        case .nested(let p): return p.jsonDump(redactValue: false)
        }
    }
}

func jsonQuote(_ s: String) -> String {
    var out = "\""
    for scalar in s.unicodeScalars {
        switch scalar {
        case "\"": out += "\\\""
        case "\\": out += "\\\\"
        case "\n": out += "\\n"
        case "\r": out += "\\r"
        case "\t": out += "\\t"
        default:
            if scalar.value < 0x20 {
                out += String(format: "\\u%04x", scalar.value)
            } else {
                out.unicodeScalars.append(scalar)
            }
        }
    }
    out += "\""
    return out
}
