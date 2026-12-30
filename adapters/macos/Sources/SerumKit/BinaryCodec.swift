import Foundation

/// Binary protocol codec. Mirrors core/src/codec.blood and the host-side
/// validation that mirrors core/src/validate.blood so malformed frames never
/// reach the native controls.
public enum BinaryCodec {
    // MARK: - Encoding

    public static func encodeEvent(_ event: Event) -> [UInt8] {
        var out: [UInt8] = []
        out.append(event.version)
        putStr(&out, event.node)
        out.append(event.kind.rawValue)
        putProps(&out, event.payload)
        return out
    }

    public static func encodeProps(_ props: Props) -> [UInt8] {
        var out: [UInt8] = []
        putProps(&out, props)
        return out
    }

    public static func encodeHostInfo(_ host: HostInfo) -> [UInt8] {
        var out: [UInt8] = []
        let props = Props([
            "platform": .str(host.platform),
            "locale": .str(host.locale),
            "appearance": .str(host.appearance),
            "text_scale": .u64(host.textScale),
            "reduce_motion": .bool(host.reduceMotion),
            "high_contrast": .bool(host.highContrast),
        ])
        putProps(&out, props)
        return out
    }

    private static func putStr(_ out: inout [UInt8], _ s: String) {
        let bytes = Array(s.utf8)
        putU32(&out, UInt32(bytes.count))
        out.append(contentsOf: bytes)
    }

    private static func putU32(_ out: inout [UInt8], _ v: UInt32) {
        out.append(UInt8(v & 0xFF))
        out.append(UInt8((v >> 8) & 0xFF))
        out.append(UInt8((v >> 16) & 0xFF))
        out.append(UInt8((v >> 24) & 0xFF))
    }

    private static func putU64(_ out: inout [UInt8], _ v: UInt64) {
        for i in 0..<8 { out.append(UInt8((v >> UInt64(i * 8)) & 0xFF)) }
    }

    /// Deterministic encoding: keys are sorted so the same event always yields
    /// the same bytes.
    private static func putProps(_ out: inout [UInt8], _ props: Props) {
        putU32(&out, UInt32(props.values.count))
        for key in props.values.keys.sorted() {
            putStr(&out, key)
            putValue(&out, props.values[key]!)
        }
    }

    private static func putValue(_ out: inout [UInt8], _ value: PropValue) {
        switch value {
        case .bool(let b):
            out.append(1)
            out.append(b ? 1 : 0)
        case .u64(let n):
            out.append(2)
            putU64(&out, n)
        case .i64(let n):
            out.append(3)
            putU64(&out, UInt64(bitPattern: n))
        case .str(let s):
            out.append(4)
            putStr(&out, s)
        case .bytes(let b):
            out.append(5)
            putU32(&out, UInt32(b.count))
            out.append(contentsOf: b)
        case .strList(let xs):
            out.append(6)
            putU32(&out, UInt32(xs.count))
            for s in xs { putStr(&out, s) }
        case .u64List(let xs):
            out.append(7)
            putU32(&out, UInt32(xs.count))
            for n in xs { putU64(&out, n) }
        case .table(let rows):
            out.append(8)
            putU32(&out, UInt32(rows.count))
            for row in rows { putProps(&out, row) }
        case .nested(let p):
            out.append(9)
            putProps(&out, p)
        }
    }

    // MARK: - Decoding

    private struct Reader {
        let bytes: [UInt8]
        var pos = 0

        var remaining: Int { bytes.count - pos }

        mutating func u8() throws -> UInt8 {
            guard pos < bytes.count else { throw DecodeError("truncated", offset: pos) }
            let v = bytes[pos]
            pos += 1
            return v
        }

        mutating func u32() throws -> UInt32 {
            guard remaining >= 4 else { throw DecodeError("truncated", offset: pos) }
            let v = UInt32(bytes[pos]) | (UInt32(bytes[pos + 1]) << 8) | (UInt32(bytes[pos + 2]) << 16) | (UInt32(bytes[pos + 3]) << 24)
            pos += 4
            return v
        }

        mutating func u64() throws -> UInt64 {
            guard remaining >= 8 else { throw DecodeError("truncated", offset: pos) }
            var v: UInt64 = 0
            for i in 0..<8 { v |= UInt64(bytes[pos + i]) << UInt64(i * 8) }
            pos += 8
            return v
        }

        mutating func raw(_ n: Int) throws -> [UInt8] {
            guard n >= 0, n <= remaining else { throw DecodeError("truncated", offset: pos) }
            let out = Array(bytes[pos..<(pos + n)])
            pos += n
            return out
        }

        mutating func str() throws -> String {
            let start = pos
            let n = Int(try u32())
            let bytes = try raw(n)
            guard let s = String(bytes: bytes, encoding: .utf8) else {
                throw DecodeError("invalid UTF-8 string", offset: start)
            }
            return s
        }

        mutating func boolean() throws -> Bool {
            let at = pos
            let b = try u8()
            if b == 0 { return false }
            if b == 1 { return true }
            throw DecodeError("boolean byte is not 0 or 1", offset: at)
        }
    }

    public static func decodeProps(_ bytes: [UInt8]) throws -> Props {
        var r = Reader(bytes: bytes)
        let p = try readProps(&r, depth: 0)
        guard r.remaining == 0 else { throw DecodeError("trailing bytes after props", offset: r.pos) }
        return p
    }

    private static func readProps(_ r: inout Reader, depth: Int) throws -> Props {
        let at = r.pos
        guard depth <= ProtocolConst.maxPropsDepth else { throw DecodeError("props depth exceeded", offset: at) }
        let count = Int(try r.u32())
        guard count <= r.remaining else { throw DecodeError("props count exceeds input", offset: r.pos) }
        var values: [String: PropValue] = [:]
        for _ in 0..<count {
            let key = try r.str()
            let value = try readValue(&r, depth: depth)
            // Core Props are an ordered list; lookup returns the first entry.
            if values[key] == nil { values[key] = value }
        }
        return Props(values)
    }

    private static func readValue(_ r: inout Reader, depth: Int) throws -> PropValue {
        let tagAt = r.pos
        let tag = try r.u8()
        switch tag {
        case 1:
            return .bool(try r.boolean())
        case 2:
            return .u64(try r.u64())
        case 3:
            return .i64(Int64(bitPattern: try r.u64()))
        case 4:
            return .str(try r.str())
        case 5:
            let n = Int(try r.u32())
            return .bytes(try r.raw(n))
        case 6:
            let count = Int(try r.u32())
            guard count <= r.remaining else { throw DecodeError("string list count exceeds input", offset: r.pos) }
            var xs: [String] = []
            xs.reserveCapacity(min(count, 4096))
            for _ in 0..<count { xs.append(try r.str()) }
            return .strList(xs)
        case 7:
            let count = Int(try r.u32())
            guard count <= r.remaining / 8 else { throw DecodeError("u64 list count exceeds input", offset: r.pos) }
            var xs: [UInt64] = []
            xs.reserveCapacity(min(count, 4096))
            for _ in 0..<count { xs.append(try r.u64()) }
            return .u64List(xs)
        case 8:
            guard depth + 1 <= ProtocolConst.maxPropsDepth else { throw DecodeError("props depth exceeded", offset: tagAt) }
            let count = Int(try r.u32())
            guard count <= r.remaining else { throw DecodeError("table count exceeds input", offset: r.pos) }
            var rows: [Props] = []
            rows.reserveCapacity(min(count, 4096))
            for _ in 0..<count { rows.append(try readProps(&r, depth: depth + 1)) }
            return .table(rows)
        case 9:
            return .nested(try readProps(&r, depth: depth + 1))
        default:
            throw DecodeError("unknown property value tag \(tag)", offset: tagAt)
        }
    }

    public static func decodeEvent(_ bytes: [UInt8]) throws -> Event {
        var r = Reader(bytes: bytes)
        let verAt = r.pos
        let version = try r.u8()
        guard version == UInt8(ProtocolConst.version) else { throw DecodeError("unsupported event version \(version)", offset: verAt) }
        let node = try r.str()
        let kindAt = r.pos
        let tag = try r.u8()
        guard let kind = EventKind(rawValue: tag), kind != .debugTrap else {
            throw DecodeError("unknown event tag \(tag)", offset: kindAt)
        }
        let payload = try readProps(&r, depth: 0)
        guard r.remaining == 0 else { throw DecodeError("trailing bytes after event", offset: r.pos) }
        return Event(node: node, kind: kind, payload: payload, version: version)
    }

    public static func decodeFrame(_ bytes: [UInt8]) throws -> Frame {
        var r = Reader(bytes: bytes)
        let verAt = r.pos
        let version = try r.u8()
        guard version == UInt8(ProtocolConst.version) else { throw DecodeError("unsupported frame version \(version)", offset: verAt) }
        let sequence = try r.u64()
        let root = try readNode(&r, depth: 0)
        let effectCount = Int(try r.u32())
        guard effectCount <= r.remaining else { throw DecodeError("effect count exceeds input", offset: r.pos) }
        var effects: [Effect] = []
        for _ in 0..<effectCount {
            let requestId = try r.u64()
            let kind = try r.str()
            let timeoutMs = UInt64(try r.u32())
            let scope = try r.str()
            let payload = try readProps(&r, depth: 0)
            effects.append(Effect(requestId: requestId, kind: kind, timeoutMs: timeoutMs, scope: scope, payload: payload))
        }
        guard r.remaining == 0 else { throw DecodeError("trailing bytes after frame", offset: r.pos) }
        let frame = Frame(version: version, sequence: sequence, root: root, effects: effects)
        try validateFrame(frame)
        return frame
    }

    private static func readNode(_ r: inout Reader, depth: Int) throws -> Node {
        let at = r.pos
        guard depth <= ProtocolConst.maxNodeDepth else { throw DecodeError("node depth exceeded", offset: at) }
        let idAt = r.pos
        let id = try r.str()
        guard id.utf8.count <= 128 else { throw DecodeError("node id is too long", offset: idAt) }
        let tagAt = r.pos
        let tag = try r.u8()
        guard let kind = NodeKind(rawValue: tag) else { throw DecodeError("unknown node kind tag \(tag)", offset: tagAt) }
        let props = try readProps(&r, depth: 0)
        let childCount = Int(try r.u32())
        guard childCount <= r.remaining else { throw DecodeError("child count exceeds input", offset: r.pos) }
        var children: [Node] = []
        for _ in 0..<childCount { children.append(try readNode(&r, depth: depth + 1)) }
        let eventCount = Int(try r.u8())
        guard eventCount <= r.remaining else { throw DecodeError("event count exceeds input", offset: r.pos) }
        var events: [EventKind] = []
        for _ in 0..<eventCount {
            let eat = r.pos
            let etag = try r.u8()
            guard let ev = EventKind(rawValue: etag) else { throw DecodeError("unknown event tag \(etag)", offset: eat) }
            events.append(ev)
        }
        return Node(id: id, kind: kind, props: props, children: children, events: events)
    }

    // MARK: - Host-side validation (mirrors core validation)

    private static let rawStyleKeys: Set<String> = [
        "color", "colour", "background", "foreground", "font", "font_size", "font_family", "tint", "accent",
    ]

    private static func isToken(_ s: String) -> Bool {
        let bytes = Array(s.utf8)
        if bytes.isEmpty || bytes.count > 128 { return false }
        for b in bytes {
            let ok = (b >= 48 && b <= 57) || (b >= 65 && b <= 90) || (b >= 97 && b <= 122) || b == 46 || b == 95 || b == 45
            if !ok { return false }
        }
        return true
    }

    private static func isName(_ s: String) -> Bool {
        !s.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    private static func expectedEvents(_ kind: NodeKind) -> [EventKind] {
        switch kind {
        case .button, .toolbarItem, .menuItem: return [.press]
        case .textField: return [.change, .submit, .focus]
        case .secureField: return [.change, .submit]
        case .toggle: return [.change]
        case .picker: return [.select]
        case .list: return [.select, .range]
        case .dialog: return [.dismiss, .action]
        case .sheet: return [.dismiss]
        case .navigation: return [.back, .select]
        default: return []
        }
    }

    private static func requireStr(_ p: Props, _ key: String, allowEmpty: Bool = true) throws -> String {
        guard case .str(let s)? = p.values[key] else { throw DecodeError("property '\(key)' must be a string") }
        if !allowEmpty && s.isEmpty { throw DecodeError("property '\(key)' must not be empty") }
        return s
    }

    private static func requireName(_ p: Props, _ key: String) throws {
        let s = try requireStr(p, key, allowEmpty: false)
        guard isName(s) else { throw DecodeError("accessible name '\(key)' is blank") }
    }

    private static func requireU64(_ p: Props, _ key: String) throws -> UInt64 {
        guard case .u64(let n)? = p.values[key] else { throw DecodeError("property '\(key)' must be a u64") }
        return n
    }

    private static func requireBool(_ p: Props, _ key: String) throws -> Bool {
        guard case .bool(let b)? = p.values[key] else { throw DecodeError("property '\(key)' must be a bool") }
        return b
    }

    /// Choice props are optional in the core validator: when present they must
    /// be a string from the allowed set; absent means the platform default.
    private static func requireChoice(_ p: Props, _ key: String, _ choices: Set<String>) throws {
        guard p.values[key] != nil else { return }
        let s = try requireStr(p, key)
        guard choices.contains(s) else { throw DecodeError("property '\(key)' has invalid value '\(s)'") }
    }

    private static func checkKeyedRows(_ rows: [Props], at: String) throws {
        var keys = Set<String>()
        for row in rows {
            let key = try requireStr(row, "key", allowEmpty: false)
            guard isToken(key) || key.hasPrefix("row-") || !key.isEmpty else { throw DecodeError("\(at): invalid key") }
            guard keys.insert(key).inserted else { throw DecodeError("\(at): duplicate key '\(key)'") }
            try requireName(row, "label")
        }
    }

    private static func validateNodeShape(_ node: Node) throws {
        let p = node.props
        for key in p.values.keys {
            guard !rawStyleKeys.contains(key) else { throw DecodeError("raw style property '\(key)' is not allowed") }
        }
        let want = expectedEvents(node.kind)
        var seen = Set<EventKind>()
        for e in node.events {
            guard want.contains(e) else { throw DecodeError("node '\(node.id)' declares event \(e) which \(node.kind) cannot emit") }
            guard seen.insert(e).inserted else { throw DecodeError("node '\(node.id)' declares duplicate event \(e)") }
        }
        guard seen == Set(want) else { throw DecodeError("node '\(node.id)' is missing declared events") }

        switch node.kind {
        case .root:
            try requireName(p, "title")
            try requireChoice(p, "appearance", ["light", "dark"])
            if p.values["locale"] != nil { _ = try requireStr(p, "locale", allowEmpty: true); if p.str("locale")!.isEmpty { throw DecodeError("locale must not be empty") } }
        case .text:
            _ = try requireStr(p, "text")
            try requireChoice(p, "style", ["title", "subtitle", "headline", "body", "caption", "mono"])
        case .button:
            try requireName(p, "label")
            try requireChoice(p, "role", ["normal", "primary", "destructive"])
            try requireChoice(p, "emphasis", ["normal", "quiet"])
        case .textField:
            try requireName(p, "label")
            _ = try requireStr(p, "text")
            _ = try requireU64(p, "revision")
        case .secureField:
            if p.values["text"] != nil { throw DecodeError("secret value must not appear in a frame") }
            try requireName(p, "label")
            _ = try requireU64(p, "revision")
        case .toggle:
            try requireName(p, "label")
            _ = try requireBool(p, "checked")
        case .picker:
            try requireName(p, "label")
            let options = p.table("options") ?? []
            guard !options.isEmpty else { throw DecodeError("picker options missing") }
            try checkKeyedRows(options, at: "picker '\(node.id)' options")
            let selected = try requireStr(p, "selected")
            if !selected.isEmpty && !options.contains(where: { $0.str("key") == selected }) {
                throw DecodeError("picker '\(node.id)' selected key is not an option")
            }
        case .list:
            try requireName(p, "label")
            let count = try requireU64(p, "count")
            let first = try requireU64(p, "first")
            guard case .table(let rows)? = p.values["rows"] else { throw DecodeError("list rows must be a table") }
            _ = try requireStr(p, "selected")
            guard first <= count, UInt64(rows.count) <= count - first else { throw DecodeError("list window is outside the list") }
            if count > ProtocolConst.listVirtualizeThreshold {
                guard rows.count <= 200 else { throw DecodeError("list window too large") }
            } else {
                guard first == 0, UInt64(rows.count) == count else { throw DecodeError("small list must carry every row from index 0") }
            }
            try checkKeyedRows(rows, at: "list '\(node.id)' rows")
        case .stack:
            let dir = try requireStr(p, "direction")
            guard dir == "vertical" || dir == "horizontal" else { throw DecodeError("stack direction invalid") }
            if let step = p.u64("spacing"), step > 6 { throw DecodeError("stack spacing step must be 0...6") }
        case .spacer:
            break
        case .scroll:
            try requireChoice(p, "axis", ["vertical", "horizontal", "both"])
        case .image:
            _ = try requireStr(p, "asset", allowEmpty: false)
            try requireName(p, "alt")
            try requireChoice(p, "size", ["small", "medium", "large", "fill"])
        case .progress:
            try requireName(p, "label")
            let indet = p.bool("indeterminate") ?? false
            if indet {
                if p.values["value"] != nil { throw DecodeError("indeterminate progress must not carry a value") }
            } else {
                let v = try requireU64(p, "value")
                guard v <= 100 else { throw DecodeError("progress value must be 0...100") }
            }
        case .dialog:
            try requireName(p, "title")
            _ = try requireStr(p, "message")
            guard case .table(let actions)? = p.values["actions"], !actions.isEmpty else { throw DecodeError("dialog actions missing") }
            try checkKeyedRows(actions, at: "dialog actions")
            for a in actions { try requireChoice(a, "role", ["normal", "primary", "destructive"]) }
            try requireChoice(p, "kind", ["alert", "confirm", "info"])
        case .sheet:
            try requireName(p, "title")
        case .toolbar:
            for c in node.children where c.kind != .toolbarItem { throw DecodeError("toolbar children must be toolbar items") }
        case .toolbarItem, .menuItem:
            try requireName(p, "label")
            try requireChoice(p, "role", ["normal", "primary", "destructive"])
        case .menu:
            for c in node.children where c.kind != .menuItem { throw DecodeError("menu children must be menu items") }
        case .navigation:
            guard case .table(let items)? = p.values["items"], !items.isEmpty else { throw DecodeError("navigation items missing") }
            try checkKeyedRows(items, at: "navigation items")
            guard case .strList(let path)? = p.values["path"], !path.isEmpty else { throw DecodeError("navigation path missing") }
            guard let firstKey = path.first, items.contains(where: { $0.str("key") == firstKey }) else {
                throw DecodeError("navigation path does not start at an item")
            }
            for key in path where key.isEmpty { throw DecodeError("navigation path contains an empty key") }
        case .custom:
            let name = try requireStr(p, "name", allowEmpty: false)
            guard isToken(name) else { throw DecodeError("custom view name '\(name)' is invalid") }
            try requireName(p, "label")
        }

        // Child rules.
        switch node.kind {
        case .scroll, .navigation:
            guard node.children.count == 1 else { throw DecodeError("\(node.kind) must have exactly one child") }
        case .root, .stack, .sheet, .toolbar, .menu:
            break
        default:
            guard node.children.isEmpty else { throw DecodeError("\(node.kind) '\(node.id)' must not have children") }
        }
    }

    public static func isSecretEffectKind(_ kind: String) -> Bool {
        kind == ProtocolConst.effectSecretGet || kind == ProtocolConst.effectSecretSet || kind == ProtocolConst.effectSecretDelete
    }

    private static func validateEffect(_ e: Effect) throws {
        guard isToken(e.kind) else { throw DecodeError("invalid effect kind '\(e.kind)'") }
        guard e.requestId != 0 else { throw DecodeError("effect request_id must not be 0") }
        guard e.timeoutMs >= ProtocolConst.minEffectTimeoutMs, e.timeoutMs <= ProtocolConst.maxEffectTimeoutMs else {
            throw DecodeError("effect timeout out of range")
        }
        guard !e.scope.isEmpty, e.scope.utf8.count <= 128 else { throw DecodeError("effect scope invalid") }
        let p = e.payload
        switch e.kind {
        case ProtocolConst.effectHTTPRequest:
            let method = try requireStr(p, "method")
            guard ["GET", "POST", "PUT", "PATCH", "DELETE"].contains(method) else { throw DecodeError("http method invalid") }
            let url = try requireStr(p, "url", allowEmpty: false)
            guard url.hasPrefix("https://"), url.utf8.count <= 2048 else { throw DecodeError("http url must be https") }
        case ProtocolConst.effectStorageGet, ProtocolConst.effectStorageRemove, ProtocolConst.effectSecretGet, ProtocolConst.effectSecretDelete:
            _ = try requireStr(p, "key", allowEmpty: false)
        case ProtocolConst.effectStorageSet, ProtocolConst.effectSecretSet:
            _ = try requireStr(p, "key", allowEmpty: false)
            _ = try requireStr(p, "value")
        default:
            break
        }
    }

    public static func validateFrame(_ frame: Frame) throws {
        guard frame.version == UInt8(ProtocolConst.version) else { throw DecodeError("bad frame version") }
        guard frame.root.kind == .root else { throw DecodeError("frame root is not a root node") }
        var seen = Set<String>()
        var nodes = 0
        var modals = 0

        func walk(_ n: Node, _ depth: Int) throws {
            guard depth <= ProtocolConst.maxNodeDepth else { throw DecodeError("node depth exceeded") }
            guard !n.id.isEmpty else { throw DecodeError("node id is empty") }
            guard seen.insert(n.id).inserted else { throw DecodeError("duplicate node id '\(n.id)'") }
            nodes += 1
            guard nodes <= ProtocolConst.maxFrameNodes else { throw DecodeError("too many nodes") }
            if n.kind == .dialog || n.kind == .sheet {
                modals += 1
                guard modals <= 1 else { throw DecodeError("only one modal is allowed at a time") }
            }
            try validateNodeShape(n)
            for c in n.children { try walk(c, depth + 1) }
        }
        try walk(frame.root, 0)

        var reqIds = Set<UInt64>()
        for e in frame.effects {
            try validateEffect(e)
            guard reqIds.insert(e.requestId).inserted else { throw DecodeError("duplicate effect request_id \(e.requestId)") }
        }
    }
}
