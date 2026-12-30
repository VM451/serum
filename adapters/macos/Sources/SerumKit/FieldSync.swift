import Foundation

public struct TextChange: Equatable, Sendable {
    public let text: String
    public let revision: UInt64

    public init(text: String, revision: UInt64) {
        self.text = text
        self.revision = revision
    }
}

public enum CompositionEnd: Equatable, Sendable {
    /// No outgoing change. `adoptText` is non-nil when a deferred core update
    /// should replace the control text now that composition ended.
    case noChange(adoptText: String?)
    case change(TextChange)
}

public enum CoreTextApply: Equatable, Sendable {
    /// Host text stays (stale echo with revision <= host revision).
    case ignored
    /// Core raised the revision while the host was not composing: adopt its text.
    case applied
    /// Core raised the revision during IME composition: keep the user's marked
    /// text on screen and adopt the core text after composition ends.
    case deferred
}

/// Host-owned text field state (PRD 8.1).
///
/// - The host owns the text while the user types or composes (IME).
/// - Changes go to the core with a revision number.
/// - The core overwrites text only by raising the revision; stale echoes are ignored.
/// - Text is never replaced while the platform reports marked (composing) text.
public struct FieldSyncModel: Equatable, Sendable {
    public private(set) var text: String
    public private(set) var revision: UInt64
    public private(set) var composing: Bool = false
    /// Last text sent to (or accepted from) the core.
    private var syncedText: String
    private var pendingCoreText: String?
    private var pendingCoreRevision: UInt64 = 0

    public init(text: String = "", revision: UInt64 = 0) {
        self.text = text
        self.revision = revision
        self.syncedText = text
    }

    /// Platform reported composition started (marked text present).
    public mutating func beginComposition() {
        composing = true
    }

    /// User edited the control. While composing this only updates the local
    /// text and emits nothing; otherwise it emits a change with a new revision.
    public mutating func localEdit(_ newText: String) -> TextChange? {
        text = newText
        if composing { return nil }
        if newText == syncedText { return nil }
        let base = max(revision, pendingCoreRevision)
        revision = base + 1
        pendingCoreText = nil
        pendingCoreRevision = 0
        syncedText = newText
        return TextChange(text: newText, revision: revision)
    }

    /// Platform reported composition ended. `finalText` is nil when the user
    /// cancelled the composition (marked text was abandoned).
    public mutating func endComposition(finalText: String?) -> CompositionEnd {
        composing = false
        if let final = finalText {
            text = final
        } else if let pending = pendingCoreText {
            // Cancelled composition: fall back to the core's deferred text.
            text = pending
            revision = max(revision, pendingCoreRevision)
            syncedText = pending
            pendingCoreText = nil
            pendingCoreRevision = 0
            return .noChange(adoptText: text)
        }
        if text == syncedText {
            if let pending = pendingCoreText {
                text = pending
                revision = max(revision, pendingCoreRevision)
                syncedText = pending
                pendingCoreText = nil
                pendingCoreRevision = 0
                return .noChange(adoptText: text)
            }
            return .noChange(adoptText: nil)
        }
        let base = max(revision, pendingCoreRevision)
        revision = base + 1
        pendingCoreText = nil
        pendingCoreRevision = 0
        syncedText = text
        return .change(TextChange(text: text, revision: revision))
    }

    /// A frame arrived with this field's text and revision. Returns whether the
    /// native control must adopt the core text.
    public mutating func applyCoreText(_ newText: String, revision coreRevision: UInt64) -> CoreTextApply {
        if coreRevision <= revision { return .ignored }
        if composing {
            pendingCoreText = newText
            pendingCoreRevision = coreRevision
            return .deferred
        }
        text = newText
        revision = coreRevision
        syncedText = newText
        pendingCoreText = nil
        pendingCoreRevision = 0
        return .applied
    }

    /// True when the host currently holds text the core has not accepted yet.
    public var hasUnsyncedText: Bool { text != syncedText }
}
