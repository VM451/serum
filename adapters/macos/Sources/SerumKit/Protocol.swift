import Foundation

/// Serum protocol constants (must match core/src/protocol.blood and abi/PROTOCOL.md).
public enum ProtocolConst {
    public static let version: UInt32 = 1
    public static let snapshotSchemaVersion: UInt16 = 2
    public static let listVirtualizeThreshold: UInt64 = 200
    public static let listDefaultVisible: UInt64 = 20
    public static let listOverscan: UInt64 = 10
    public static let maxFrameNodes: Int = 10_000
    public static let maxNodeDepth: Int = 64
    public static let maxPropsDepth: Int = 16
    public static let watchdogMs: UInt64 = 2000
    public static let minEffectTimeoutMs: UInt64 = 1
    public static let maxEffectTimeoutMs: UInt64 = 600_000

    public static let effectHTTPRequest = "http.request"
    public static let effectStorageGet = "storage.get"
    public static let effectStorageSet = "storage.set"
    public static let effectStorageRemove = "storage.remove"
    public static let effectSecretGet = "secret.get"
    public static let effectSecretSet = "secret.set"
    public static let effectSecretDelete = "secret.delete"

    public static let builtinEffects: [String] = [
        effectHTTPRequest, effectStorageGet, effectStorageSet, effectStorageRemove,
        effectSecretGet, effectSecretSet, effectSecretDelete,
    ]
}

public enum NodeKind: UInt8, CaseIterable, Sendable {
    case root = 1, text, button, textField, secureField, toggle, picker, list, stack, spacer
    case scroll, image, progress, dialog, sheet, toolbar, toolbarItem, menu, menuItem, navigation, custom
}

public enum EventKind: UInt8, CaseIterable, Sendable {
    case press = 1, change, submit, focus, select, range, dismiss, action, back, lifecycle, effectResult, debugTrap
}

public enum PropValue: Equatable, Sendable {
    case bool(Bool)
    case u64(UInt64)
    case i64(Int64)
    case str(String)
    case bytes([UInt8])
    case strList([String])
    case u64List([UInt64])
    case table([Props])
    case nested(Props)
}

public struct Props: Equatable, Sendable {
    public var values: [String: PropValue]

    public init(_ values: [String: PropValue] = [:]) {
        self.values = values
    }

    public var isEmpty: Bool { values.isEmpty }

    public subscript(key: String) -> PropValue? {
        get { values[key] }
        set { values[key] = newValue }
    }

    public func str(_ key: String) -> String? {
        if case .str(let s)? = values[key] { return s }
        return nil
    }

    public func u64(_ key: String) -> UInt64? {
        if case .u64(let n)? = values[key] { return n }
        return nil
    }

    public func bool(_ key: String) -> Bool? {
        if case .bool(let b)? = values[key] { return b }
        return nil
    }

    public func strs(_ key: String) -> [String]? {
        if case .strList(let xs)? = values[key] { return xs }
        return nil
    }

    public func table(_ key: String) -> [Props]? {
        if case .table(let rows)? = values[key] { return rows }
        return nil
    }

    public func nested(_ key: String) -> Props? {
        if case .nested(let p)? = values[key] { return p }
        return nil
    }
}

public struct Node: Equatable, Sendable {
    public var id: String
    public var kind: NodeKind
    public var props: Props
    public var children: [Node]
    public var events: [EventKind]

    public init(id: String, kind: NodeKind, props: Props = Props(), children: [Node] = [], events: [EventKind] = []) {
        self.id = id
        self.kind = kind
        self.props = props
        self.children = children
        self.events = events
    }

    /// Depth-first search by node id.
    public func find(_ target: String) -> Node? {
        if id == target { return self }
        for child in children {
            if let hit = child.find(target) { return hit }
        }
        return nil
    }

    /// True when any descendant has the given node id.
    public func contains(_ target: String) -> Bool {
        find(target) != nil
    }

    public var allIds: [String] {
        var out = [id]
        for child in children { out.append(contentsOf: child.allIds) }
        return out
    }

    public var nodeCount: Int {
        1 + children.reduce(0) { $0 + $1.nodeCount }
    }
}

public struct Effect: Equatable, Sendable {
    public var requestId: UInt64
    public var kind: String
    public var timeoutMs: UInt64
    public var scope: String
    public var payload: Props

    public init(requestId: UInt64, kind: String, timeoutMs: UInt64, scope: String, payload: Props = Props()) {
        self.requestId = requestId
        self.kind = kind
        self.timeoutMs = timeoutMs
        self.scope = scope
        self.payload = payload
    }
}

public struct Frame: Equatable, Sendable {
    public var version: UInt8
    public var sequence: UInt64
    public var root: Node
    public var effects: [Effect]

    public init(version: UInt8 = 1, sequence: UInt64, root: Node, effects: [Effect] = []) {
        self.version = version
        self.sequence = sequence
        self.root = root
        self.effects = effects
    }

    public func find(_ id: String) -> Node? { root.find(id) }
}

public struct Event: Equatable, Sendable {
    public var version: UInt8
    public var node: String
    public var kind: EventKind
    public var payload: Props

    public init(node: String, kind: EventKind, payload: Props = Props(), version: UInt8 = 1) {
        self.version = version
        self.node = node
        self.kind = kind
        self.payload = payload
    }

    public static func press(_ node: String, payload: Props = Props()) -> Event {
        Event(node: node, kind: .press, payload: payload)
    }

    public static func change(_ node: String, payload: Props) -> Event {
        Event(node: node, kind: .change, payload: payload)
    }

    public static func select(_ node: String, key: String) -> Event {
        Event(node: node, kind: .select, payload: Props(["key": .str(key)]))
    }

    public static func submit(_ node: String) -> Event {
        Event(node: node, kind: .submit)
    }

    public static func focus(_ node: String) -> Event {
        Event(node: node, kind: .focus)
    }

    public static func action(_ node: String, key: String) -> Event {
        Event(node: node, kind: .action, payload: Props(["key": .str(key)]))
    }

    public static func dismiss(_ node: String) -> Event {
        Event(node: node, kind: .dismiss)
    }

    public static func back(_ node: String) -> Event {
        Event(node: node, kind: .back)
    }

    public static func lifecycle(_ name: String, extra: [String: PropValue] = [:]) -> Event {
        var payload = extra
        payload["name"] = .str(name)
        return Event(node: "app", kind: .lifecycle, payload: Props(payload))
    }

    public static func range(_ node: String, first: UInt64, visible: UInt64) -> Event {
        Event(node: node, kind: .range, payload: Props(["first": .u64(first), "visible": .u64(visible)]))
    }

    public static func effectResult(requestId: UInt64, status: String, result: Props = Props()) -> Event {
        Event(
            node: "app",
            kind: .effectResult,
            payload: Props([
                "request_id": .u64(requestId),
                "status": .str(status),
                "result": .nested(result),
            ])
        )
    }

    /// Debug-only trap injection. The core traps before touching its state.
    public static func debugTrap() -> Event {
        Event(node: "app", kind: .debugTrap, payload: Props(["trigger": .str("host")]))
    }
}

public struct HostInfo: Equatable, Sendable {
    public var platform: String
    public var locale: String
    public var appearance: String
    public var textScale: UInt64
    public var reduceMotion: Bool
    public var highContrast: Bool

    public init(
        platform: String = "macos",
        locale: String = "en-US",
        appearance: String = "light",
        textScale: UInt64 = 100,
        reduceMotion: Bool = false,
        highContrast: Bool = false
    ) {
        self.platform = platform
        self.locale = locale
        self.appearance = appearance
        self.textScale = textScale
        self.reduceMotion = reduceMotion
        self.highContrast = highContrast
    }
}

public struct AppManifest: Equatable, Sendable {
    public var name: String
    public var protocolVersion: UInt64
    public var snapshotVersion: UInt64
    public var customViews: [String]
    public var customEffects: [String]
    public var builtinEffects: [String]

    public init(
        name: String,
        protocolVersion: UInt64,
        snapshotVersion: UInt64,
        customViews: [String],
        customEffects: [String],
        builtinEffects: [String]
    ) {
        self.name = name
        self.protocolVersion = protocolVersion
        self.snapshotVersion = snapshotVersion
        self.customViews = customViews
        self.customEffects = customEffects
        self.builtinEffects = builtinEffects
    }
}

public struct DecodeError: Error, Equatable, CustomStringConvertible, Sendable {
    public let message: String
    public let offset: Int

    public init(_ message: String, offset: Int = 0) {
        self.message = message
        self.offset = offset
    }

    public var description: String { "decode error at byte \(offset): \(message)" }
}

public enum CoreError: Error, CustomStringConvertible {
    case protocolMismatch(expected: UInt32, got: UInt32)
    case threadRejected(Int32)
    case trap(code: Int32, message: String, during: String)
    case createFailed
    case invalidEvent
    case badFrame(DecodeError)
    case snapshotFailed
    case inspectFailed
    case closed
    case missingCustomView(String)
    case missingCustomEffect(String)
    case invalidManifest(String)

    public var description: String {
        switch self {
        case .protocolMismatch(let expected, let got):
            return "Serum protocol mismatch: host expects \(expected), core library reports \(got). Update the core library and the adapter together."
        case .threadRejected(let code):
            return "Blood runtime rejected the foreign thread (code \(code))."
        case .trap(let code, let message, let during):
            return "Serum core trap during \(during): code \(code): \(message)"
        case .createFailed:
            return "Serum core refused to create an app instance (invalid host info or out of memory)."
        case .invalidEvent:
            return "Serum core rejected the event (null frame, no trap)."
        case .badFrame(let err):
            return "Serum core returned an invalid frame: \(err.description)"
        case .snapshotFailed:
            return "Serum core could not produce a snapshot."
        case .inspectFailed:
            return "Serum core could not produce the JSON tree dump."
        case .closed:
            return "Serum core instance is closed."
        case .missingCustomView(let name):
            return "Missing custom view registration '\(name)' for platform macos. Refusing to start."
        case .missingCustomEffect(let name):
            return "Missing custom effect handler '\(name)' for platform macos. Refusing to start."
        case .invalidManifest(let why):
            return "Invalid Serum app manifest: \(why)"
        }
    }
}
