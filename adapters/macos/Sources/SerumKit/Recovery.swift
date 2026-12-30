import Foundation

public enum RecoveryPlan: Equatable, Sendable {
    /// First trap: discard the instance and restore the last healthy snapshot.
    case restore(snapshot: [UInt8]?)
    /// Restore trapped again (retry counter): start clean and keep the bad
    /// snapshot for diagnosis.
    case startClean(badSnapshot: [UInt8]?)
}

/// Pure recovery policy (PRD section 9):
/// - core trap -> discard instance, restore last snapshot;
/// - trap again on restore -> start clean, keep the bad snapshot;
/// - a healthy dispatch resets the retry counter.
public struct RecoveryPolicy: Equatable, Sendable {
    public private(set) var lastGoodSnapshot: [UInt8]?
    public private(set) var badSnapshot: [UInt8]?
    public private(set) var restoreAttempted: Bool = false
    public private(set) var trapsSeen: Int = 0

    public init(lastGoodSnapshot: [UInt8]? = nil) {
        self.lastGoodSnapshot = lastGoodSnapshot
    }

    /// Record a healthy dispatch (with the snapshot that corresponds to it).
    public mutating func noteHealthy(snapshot: [UInt8]?) {
        if let s = snapshot { lastGoodSnapshot = s }
        restoreAttempted = false
    }

    /// Record a core trap and decide what the host does next.
    public mutating func noteTrap() -> RecoveryPlan {
        trapsSeen += 1
        if restoreAttempted {
            badSnapshot = lastGoodSnapshot
            lastGoodSnapshot = nil
            restoreAttempted = false
            return .startClean(badSnapshot: badSnapshot)
        }
        restoreAttempted = true
        return .restore(snapshot: lastGoodSnapshot)
    }

    /// The create call for the restore failed without a trap; fall back to a
    /// clean start with the same diagnostic snapshot.
    public mutating func noteRestoreFailed() -> RecoveryPlan {
        badSnapshot = lastGoodSnapshot
        lastGoodSnapshot = nil
        restoreAttempted = false
        return .startClean(badSnapshot: badSnapshot)
    }
}

public struct ReconcileUpdate: Equatable, Sendable {
    public var accepted: Bool
    public var stale: Bool
    public var added: [String]
    public var removed: [String]
    public var typeReplaced: [String]
    public var updated: [String]
}

/// Matches nodes by ID and type between frames. Frames older than or equal to
/// the applied sequence are dropped. A type change is reported so the host
/// replaces the control.
public struct Reconciler: Sendable {
    public private(set) var lastSequence: UInt64 = 0
    private var nodes: [String: Node] = [:]

    public init() {}

    public mutating func apply(_ frame: Frame) -> ReconcileUpdate {
        if frame.sequence <= lastSequence {
            return ReconcileUpdate(accepted: false, stale: true, added: [], removed: [], typeReplaced: [], updated: [])
        }
        var incoming: [String: Node] = [:]
        var order: [String] = []
        func walk(_ n: Node) {
            incoming[n.id] = n
            order.append(n.id)
            for c in n.children { walk(c) }
        }
        walk(frame.root)

        var added: [String] = []
        var updated: [String] = []
        var typeReplaced: [String] = []
        for id in order {
            guard let new = incoming[id] else { continue }
            guard let old = nodes[id] else {
                added.append(id)
                continue
            }
            if old.kind != new.kind {
                typeReplaced.append(id)
            } else if old.props != new.props || old.events != new.events || old.children.map({ $0.id }) != new.children.map({ $0.id }) {
                updated.append(id)
            }
        }
        let removed = nodes.keys.filter { incoming[$0] == nil }.sorted()
        nodes = incoming
        lastSequence = frame.sequence
        return ReconcileUpdate(accepted: true, stale: false, added: added, removed: removed, typeReplaced: typeReplaced, updated: updated)
    }

    public mutating func reset() {
        lastSequence = 0
        nodes = [:]
    }

    public var nodeCount: Int { nodes.count }
}
