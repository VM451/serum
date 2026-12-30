import Foundation

/// Disk persistence for the last healthy snapshot and for bad snapshots kept
/// for diagnosis after a repeated trap. Stores live outside the secrets store:
/// snapshots never contain secret values.
public protocol SnapshotStore {
    func load() -> [UInt8]?
    func save(_ bytes: [UInt8])
    func saveBadSnapshot(_ bytes: [UInt8])
}

public final class FileSnapshotStore: SnapshotStore {
    public let directory: URL
    public var snapshotURL: URL { directory.appendingPathComponent("state.snap") }
    public var badSnapshotURL: URL { directory.appendingPathComponent("state.bad.snap") }

    public init(directory: URL) {
        self.directory = directory
    }

    public static func defaultStore(appName: String = "SerumReference") -> FileSnapshotStore {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSTemporaryDirectory())
        return FileSnapshotStore(directory: base.appendingPathComponent(appName, isDirectory: true))
    }

    public func load() -> [UInt8]? {
        guard let data = try? Data(contentsOf: snapshotURL) else { return nil }
        return [UInt8](data)
    }

    public func save(_ bytes: [UInt8]) {
        write(bytes, to: snapshotURL)
    }

    public func saveBadSnapshot(_ bytes: [UInt8]) {
        write(bytes, to: badSnapshotURL)
    }

    private func write(_ bytes: [UInt8], to url: URL) {
        do {
            try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            try Data(bytes).write(to: url, options: .atomic)
        } catch {
            NSLog("Serum snapshot store: could not write %@: %@", url.path, "\(error)")
        }
    }
}

public final class InMemorySnapshotStore: SnapshotStore {
    public private(set) var snapshot: [UInt8]?
    public private(set) var badSnapshot: [UInt8]?
    public init(snapshot: [UInt8]? = nil) { self.snapshot = snapshot }
    public func load() -> [UInt8]? { snapshot }
    public func save(_ bytes: [UInt8]) { snapshot = bytes }
    public func saveBadSnapshot(_ bytes: [UInt8]) { badSnapshot = bytes }
}

private final class WatchdogFlag: @unchecked Sendable {
    var fired = false
}

/// Host orchestrator: owns the core session, applies frames on the main
/// actor, keeps field text in sync, runs effects, recovers from traps and
/// persists snapshots. Platform services (SwiftUI, effects) live outside.
@MainActor
public final class AppModel: ObservableObject {
    public enum StartupState: Equatable {
        case starting
        case ready
        case failed(String)
    }

    @Published public private(set) var state: StartupState = .starting
    @Published public private(set) var frame: Frame?
    @Published public private(set) var busy = false
    @Published public private(set) var notification: String?
    @Published public private(set) var diagnostics: [String] = []
    @Published public private(set) var fieldTick: UInt64 = 0
    @Published public var showInspector = false
    @Published public private(set) var inspectorJSON = ""
    @Published public private(set) var watchdogCount: UInt64 = 0
    @Published public private(set) var recoveryCount: UInt64 = 0

    public let host: HostInfo
    public let registry: EffectRegistry
    public let customViews: Set<String>
    public var watchdogMs: UInt64 = ProtocolConst.watchdogMs
    public var failOnBadFrame: Bool = {
        #if DEBUG
        return true
        #else
        return false
        #endif
    }()

    private var session: CoreSession?
    private var policy: RecoveryPolicy
    private var reconciler = Reconciler()
    private var fields: [String: FieldSyncModel] = [:]
    private let snapshotStore: SnapshotStore?
    private var lastGoodFrame: Frame?
    private var pendingEvents: [Event] = []
    private var draining = false
    private var pendingPersist: [UInt8]?
    private var persistTask: Task<Void, Never>?
    private var started = false

    private lazy var executor: EffectExecutor = {
        EffectExecutor(
            registry: registry,
            emitResult: { [weak self] event in
                Task { @MainActor [weak self] in self?.submit(event) }
            },
            emitDiagnostic: { [weak self] message in
                Task { @MainActor [weak self] in self?.logDiagnostic(message) }
            }
        )
    }()

    public init(
        host: HostInfo,
        registry: EffectRegistry,
        customViews: Set<String>,
        snapshotStore: SnapshotStore? = nil
    ) {
        self.host = host
        self.registry = registry
        self.customViews = customViews
        self.snapshotStore = snapshotStore
        let saved = snapshotStore?.load()
        self.policy = RecoveryPolicy(lastGoodSnapshot: saved)
    }

    // MARK: - Startup

    public func start() async {
        guard !started else { return }
        started = true
        do {
            let saved = snapshotStore?.load()
            let session = try CoreSession(
                host: host,
                savedSnapshot: saved,
                registeredViews: customViews,
                registeredEffects: registry.kinds
            )
            self.session = session
            let first = try await session.dispatchAsync(.lifecycle("start"))
            await applyFrame(first)
            state = .ready
            if !pendingEvents.isEmpty && !draining {
                Task { [weak self] in await self?.drain() }
            }
        } catch {
            state = .failed("\(error)")
        }
    }

    // MARK: - Event submission (FIFO)

    public func submit(_ event: Event) {
        guard case .ready = state else {
            if case .starting = state {
                pendingEvents.append(event)
            }
            return
        }
        pendingEvents.append(event)
        if !draining {
            Task { [weak self] in await self?.drain() }
        }
    }

    private func drain() async {
        if draining { return }
        draining = true
        while !pendingEvents.isEmpty {
            let ev = pendingEvents.removeFirst()
            await process(ev)
        }
        draining = false
    }

    private func process(_ event: Event) async {
        guard let session else { return }
        let flag = WatchdogFlag()
        let limitNs = watchdogMs * 1_000_000
        let call = Task { try await session.dispatchAsync(event) }
        let watchdog = Task { [weak self] in
            do {
                try await Task.sleep(nanoseconds: limitNs)
            } catch {
                return
            }
            if Task.isCancelled { return }
            flag.fired = true
            self?.busy = true
            self?.watchdogCount += 1
            self?.logDiagnostic("Watchdog: serum_dispatch exceeded \(self?.watchdogMs ?? 0) ms; showing busy state. The host does not kill the core thread.")
        }
        do {
            let frame = try await call.value
            watchdog.cancel()
            if flag.fired {
                busy = false
                logDiagnostic("Watchdog: the slow core call completed; applying its frame.")
            }
            await applyFrame(frame)
        } catch let error as CoreError {
            watchdog.cancel()
            busy = false
            await handleCoreError(error, event: event)
        } catch {
            watchdog.cancel()
            busy = false
            logDiagnostic("Core call failed: \(error)")
        }
    }

    private func handleCoreError(_ error: CoreError, event: Event) async {
        switch error {
        case .trap:
            logDiagnostic("Core trap detected: \(error)")
            await recoverFromTrap()
        case .badFrame(let decodeError):
            // Keep the last good UI, log, and fail loudly in debug builds.
            logDiagnostic("Invalid frame from core (kept last good UI): \(decodeError.description)")
            notification = "Serum received an invalid frame and kept the last good UI."
            if failOnBadFrame {
                assertionFailure("Serum: invalid frame from core: \(decodeError.description)")
            }
        case .invalidEvent:
            logDiagnostic("Core rejected event \(event.kind) for node '\(event.node)'.")
        case .closed:
            logDiagnostic("Core instance is closed; event dropped.")
        default:
            logDiagnostic("Core error during dispatch: \(error)")
            notification = "\(error)"
        }
    }

    // MARK: - Frame application

    private func applyFrame(_ frame: Frame) async {
        let update = reconciler.apply(frame)
        guard update.accepted else {
            logDiagnostic("Dropped stale frame sequence \(frame.sequence) (last applied \(reconciler.lastSequence)).")
            return
        }
        lastGoodFrame = frame
        self.frame = frame
        syncFields(in: frame)
        let alive = Self.aliveScopes(in: frame)
        executor.cancelScopes(notAlive: alive)
        for effect in frame.effects {
            executor.submit(effect)
        }
        if let session {
            do {
                let snap = try await session.snapshotAsync()
                policy.noteHealthy(snapshot: snap)
                schedulePersist(snap)
            } catch {
                logDiagnostic("Snapshot after dispatch failed: \(error)")
            }
        }
    }

    /// Scopes that are still alive in a frame: "app" always; "screen.X" when a
    /// node named "screen.X" exists. Unknown scope patterns stay alive.
    public nonisolated static func aliveScopes(in frame: Frame) -> Set<String> {
        var alive: Set<String> = ["app"]
        func walk(_ n: Node) {
            if n.id.hasPrefix("screen.") { alive.insert(n.id) }
            for c in n.children { walk(c) }
        }
        walk(frame.root)
        return alive
    }

    private nonisolated static func isScopeAlive(_ scope: String, alive: Set<String>) -> Bool {
        if scope == "app" { return true }
        if scope.hasPrefix("screen.") { return alive.contains(scope) }
        return true
    }

    private func syncFields(in frame: Frame) {
        var seen = Set<String>()
        var changed = false
        func walk(_ n: Node) {
            if n.kind == .textField {
                let id = n.id
                let text = n.props.str("text") ?? ""
                let rev = n.props.u64("revision") ?? 0
                seen.insert(id)
                if var existing = fields[id] {
                    let before = existing
                    _ = existing.applyCoreText(text, revision: rev)
                    if existing != before { fields[id] = existing; changed = true }
                } else {
                    fields[id] = FieldSyncModel(text: text, revision: rev)
                    changed = true
                }
            } else if n.kind == .secureField {
                let id = n.id
                let rev = n.props.u64("revision") ?? 0
                seen.insert(id)
                if var existing = fields[id] {
                    let before = existing
                    _ = existing.applyCoreText("", revision: rev)
                    if existing != before { fields[id] = existing; changed = true }
                } else {
                    fields[id] = FieldSyncModel(text: "", revision: rev)
                    changed = true
                }
            }
            for c in n.children { walk(c) }
        }
        walk(frame.root)
        for id in fields.keys where !seen.contains(id) {
            fields.removeValue(forKey: id)
            changed = true
        }
        if changed { fieldTick &+= 1 }
    }

    // MARK: - Field editing (host-owned text, IME guard)

    public func fieldModel(_ id: String) -> FieldSyncModel {
        fields[id] ?? FieldSyncModel()
    }

    public func fieldText(_ id: String) -> String {
        fields[id]?.text ?? ""
    }

    public func userEditedField(_ id: String, text: String) {
        var model = fields[id] ?? FieldSyncModel()
        let change = model.localEdit(text)
        fields[id] = model
        fieldTick &+= 1
        if let change {
            submit(.change(id, payload: Props([
                "revision": .u64(change.revision),
                "text": .str(change.text),
            ])))
        }
    }

    public func fieldBeganComposition(_ id: String) {
        var model = fields[id] ?? FieldSyncModel()
        model.beginComposition()
        fields[id] = model
        fieldTick &+= 1
    }

    public func fieldEndedComposition(_ id: String, finalText: String?) {
        var model = fields[id] ?? FieldSyncModel()
        let result = model.endComposition(finalText: finalText)
        fields[id] = model
        fieldTick &+= 1
        switch result {
        case .noChange:
            break
        case .change(let change):
            submit(.change(id, payload: Props([
                "revision": .u64(change.revision),
                "text": .str(change.text),
            ])))
        }
    }

    // MARK: - Convenience event senders

    public func press(_ id: String) { submit(.press(id)) }

    public func toggle(_ id: String, checked: Bool) {
        submit(.change(id, payload: Props(["checked": .bool(checked)])))
    }

    public func select(_ id: String, key: String) { submit(.select(id, key: key)) }

    public func listRange(_ id: String, first: UInt64, visible: UInt64) {
        submit(.range(id, first: first, visible: visible))
    }

    public func focus(_ id: String) { submit(.focus(id)) }

    public func submitField(_ id: String) { submit(.submit(id)) }

    public func dialogAction(_ nodeId: String, key: String) { submit(.action(nodeId, key: key)) }

    public func dismissDialog(_ nodeId: String) { submit(.dismiss(nodeId)) }

    public func navigationBack(_ nodeId: String) { submit(.back(nodeId)) }

    public func systemAppearance(_ appearance: String) {
        submit(.lifecycle("appearance", extra: ["appearance": .str(appearance)]))
    }

    public func systemLocale(_ locale: String) {
        submit(.lifecycle("locale", extra: ["locale": .str(locale)]))
    }

    /// Debug-only trap injection to demonstrate recovery (F8).
    public func injectTrap() {
        submit(.debugTrap())
    }

    public func dumpTree() async {
        guard let session else { return }
        do {
            inspectorJSON = try await session.inspectAsync()
            showInspector = true
        } catch {
            logDiagnostic("serum_inspect failed: \(error)")
            notification = "Could not dump the tree: \(error)"
        }
    }

    // MARK: - Recovery

    private func recoverFromTrap() async {
        recoveryCount += 1
        session?.destroy()
        session = nil
        executor.cancelAll()
        reconciler.reset()
        var plan = policy.noteTrap()
        var attempts = 0
        while attempts < 4 {
            attempts += 1
            let snapshot: [UInt8]?
            switch plan {
            case .restore(let snap):
                snapshot = snap
                notification = "Serum core trapped. The instance was discarded and the last saved state was restored."
            case .startClean(let bad):
                snapshot = nil
                if let bad { snapshotStore?.saveBadSnapshot(bad) }
                notification = "Serum core trapped again while restoring. The app started clean and kept the bad snapshot for diagnosis."
            }
            do {
                let session = try CoreSession(
                    host: host,
                    savedSnapshot: snapshot,
                    registeredViews: customViews,
                    registeredEffects: registry.kinds
                )
                let frame = try await session.dispatchAsync(.lifecycle("resume"))
                self.session = session
                await applyFrame(frame)
                return
            } catch let error as CoreError {
                logDiagnostic("Recovery attempt \(attempts) failed: \(error)")
                if case .trap = error {
                    plan = policy.noteTrap()
                } else if case .restore = plan {
                    plan = policy.noteRestoreFailed()
                } else {
                    state = .failed("Serum could not restart: \(error)")
                    return
                }
            } catch {
                state = .failed("Serum could not restart: \(error)")
                return
            }
        }
        state = .failed("Serum core kept trapping during recovery. The bad snapshot was kept for diagnosis.")
    }

    // MARK: - Snapshot persistence

    private func schedulePersist(_ snapshot: [UInt8]) {
        guard let snapshotStore else { return }
        pendingPersist = snapshot
        if persistTask != nil { return }
        persistTask = Task { [weak self] in
            try? await Task.sleep(nanoseconds: 250_000_000)
            guard let self else { return }
            if let bytes = self.pendingPersist {
                snapshotStore.save(bytes)
                self.pendingPersist = nil
            }
            self.persistTask = nil
        }
    }

    /// Flush the latest snapshot now (window close, quit, suspend).
    public func persistNow() {
        persistTask?.cancel()
        persistTask = nil
        if let bytes = pendingPersist ?? policy.lastGoodSnapshot {
            snapshotStore?.save(bytes)
            pendingPersist = nil
        }
    }

    public func shutdown() {
        persistNow()
        executor.cancelAll()
        session?.destroy()
        session = nil
    }

    public func dismissNotification() {
        notification = nil
    }

    public func logDiagnostic(_ message: String) {
        diagnostics.append(message)
        if diagnostics.count > 200 { diagnostics.removeFirst(diagnostics.count - 200) }
        NSLog("Serum: %@", message)
    }

    public var lastGoodFrameSequence: UInt64? { lastGoodFrame?.sequence }
}
