import XCTest
import Foundation
@testable import SerumKit

final class FieldSyncTests: XCTestCase {
    func testLocalEditEmitsIncreasingRevisions() {
        var m = FieldSyncModel()
        let c1 = m.localEdit("A")
        XCTAssertEqual(c1, TextChange(text: "A", revision: 1))
        let c2 = m.localEdit("Ad")
        XCTAssertEqual(c2, TextChange(text: "Ad", revision: 2))
        XCTAssertEqual(m.text, "Ad")
        XCTAssertEqual(m.revision, 2)
        // Same text emits nothing.
        XCTAssertNil(m.localEdit("Ad"))
    }

    func testStaleEchoIsIgnored() {
        var m = FieldSyncModel()
        _ = m.localEdit("Ada") // rev 1
        // Core echoes our own change with the same revision: keep host text.
        XCTAssertEqual(m.applyCoreText("Ada", revision: 1), .ignored)
        XCTAssertEqual(m.text, "Ada")
        // Even an older revision with different text must not replace host text.
        XCTAssertEqual(m.applyCoreText("Old", revision: 0), .ignored)
        XCTAssertEqual(m.text, "Ada")
    }

    func testCoreOverwriteByHigherRevisionIsApplied() {
        var m = FieldSyncModel(text: "Ada", revision: 1)
        // Core programmatic clear bumps revision to 2.
        XCTAssertEqual(m.applyCoreText("", revision: 2), .applied)
        XCTAssertEqual(m.text, "")
        XCTAssertEqual(m.revision, 2)
        // Stale host echo at revision 1 can no longer emit a lower revision.
        let c = m.localEdit("Echo")
        XCTAssertEqual(c, TextChange(text: "Echo", revision: 3))
    }

    func testCompositionSuppressesEventsAndBlocksReplacement() {
        var m = FieldSyncModel(text: "Ada", revision: 1)
        XCTAssertEqual(m.applyCoreText("Ada", revision: 2), .applied)
        m.beginComposition()
        // Thai/Japanese/Chinese/emoji marked text arrives locally; nothing is emitted.
        XCTAssertNil(m.localEdit("ก"))
        XCTAssertNil(m.localEdit("กํ"))
        XCTAssertNil(m.localEdit("กำ"))
        XCTAssertNil(m.localEdit("กำ😀"))
        XCTAssertEqual(m.text, "กำ😀")
        XCTAssertEqual(m.revision, 2)
        // A core overwrite arriving during composition is deferred, never applied.
        XCTAssertEqual(m.applyCoreText("Reset", revision: 3), .deferred)
        XCTAssertEqual(m.text, "กำ😀")
        // Composition commits: one change with revision above the deferred core revision.
        let end = m.endComposition(finalText: "กำ😀")
        XCTAssertEqual(end, .change(TextChange(text: "กำ😀", revision: 4)))
        XCTAssertFalse(m.composing)
        XCTAssertEqual(m.text, "กำ😀")
    }

    func testCancelledCompositionAdoptsDeferredCoreText() {
        var m = FieldSyncModel(text: "Ada", revision: 1)
        m.beginComposition()
        _ = m.localEdit("あ")
        XCTAssertEqual(m.applyCoreText("", revision: 2), .deferred)
        let end = m.endComposition(finalText: nil)
        XCTAssertEqual(end, .noChange(adoptText: ""))
        XCTAssertEqual(m.text, "")
        XCTAssertEqual(m.revision, 2)
        XCTAssertFalse(m.composing)
    }

    func testCompositionEndingWithoutChangeEmitsNothing() {
        var m = FieldSyncModel(text: "Ada", revision: 1)
        m.beginComposition()
        _ = m.localEdit("Ada")
        XCTAssertEqual(m.endComposition(finalText: "Ada"), .noChange(adoptText: nil))
        XCTAssertEqual(m.revision, 1)
    }

    func testUnicodeTextRoundTrips() {
        var m = FieldSyncModel()
        let samples = ["สวัสดี", "こんにちは", "你好", "😀🎉", "e\u{301}"]
        for s in samples {
            let c = m.localEdit(s)
            XCTAssertEqual(c?.text, s)
            XCTAssertEqual(m.applyCoreText(s, revision: m.revision), .ignored)
        }
    }
}

final class ControlledTask: EffectTask {
    private let lock = NSLock()
    private var _cancelled = 0
    private let onCancel: () -> Void
    init(onCancel: @escaping () -> Void = {}) { self.onCancel = onCancel }
    func cancel() {
        lock.lock()
        _cancelled += 1
        lock.unlock()
        onCancel()
    }
    var cancelled: Int {
        lock.lock()
        defer { lock.unlock() }
        return _cancelled
    }
}

final class ControlledHandler: EffectHandler {
    private let lock = NSLock()
    private var _starts: [(Effect, (EffectOutcome) -> Void)] = []
    private var _tasks: [ControlledTask] = []
    var autoFinish: EffectOutcome?

    func start(_ effect: Effect, finish: @escaping (EffectOutcome) -> Void) -> EffectTask? {
        let task = ControlledTask()
        lock.lock()
        _starts.append((effect, finish))
        _tasks.append(task)
        let auto = autoFinish
        lock.unlock()
        if let auto { finish(auto) }
        return task
    }

    var starts: [(Effect, (EffectOutcome) -> Void)] {
        lock.lock()
        defer { lock.unlock() }
        return _starts
    }

    var tasks: [ControlledTask] {
        lock.lock()
        defer { lock.unlock() }
        return _tasks
    }
}

final class EventBox: @unchecked Sendable {
    private let lock = NSLock()
    private var _events: [String] = []
    private var _diagnostics: [String] = []

    func result(_ event: Event) {
        let detail = describe(event)
        lock.lock()
        _events.append(detail)
        lock.unlock()
    }

    func diagnostic(_ message: String) {
        lock.lock()
        _diagnostics.append(message)
        lock.unlock()
    }

    private func describe(_ event: Event) -> String {
        let id = event.payload.u64("request_id") ?? 0
        let status = event.payload.str("status") ?? "?"
        return "\(event.kind.jsonName):\(id):\(status)"
    }

    var events: [String] {
        lock.lock()
        defer { lock.unlock() }
        return _events
    }

    var diagnostics: [String] {
        lock.lock()
        defer { lock.unlock() }
        return _diagnostics
    }
}

func waitUntilSync(_ timeout: TimeInterval = 2.0, _ condition: () -> Bool) -> Bool {
    let deadline = Date().addingTimeInterval(timeout)
    while Date() < deadline {
        if condition() { return true }
        Thread.sleep(forTimeInterval: 0.005)
    }
    return condition()
}

final class EffectExecutorTests: XCTestCase {
    private func makeExecutor(registry: EffectRegistry, box: EventBox) -> EffectExecutor {
        EffectExecutor(
            registry: registry,
            emitResult: { box.result($0) },
            emitDiagnostic: { box.diagnostic($0) }
        )
    }

    func testSuccessDeliveredExactlyOnceEvenIfHandlerReportsTwice() {
        let registry = EffectRegistry()
        let handler = ControlledHandler()
        try! registry.register("http.request", handler)
        let box = EventBox()
        let exec = makeExecutor(registry: registry, box: box)
        let effect = Effect(requestId: 7, kind: "http.request", timeoutMs: 5000, scope: "screen.network")
        exec.submit(effect)
        XCTAssertEqual(handler.starts.count, 1)
        XCTAssertEqual(exec.activeCount, 1)
        let finish = handler.starts[0].1
        finish(.success(Props(["status": .u64(200), "bytes": .u64(10)])))
        finish(.failure("late"))
        finish(.success())
        XCTAssertEqual(box.events, ["effect_result:7:success"])
        XCTAssertEqual(exec.activeCount, 0)
        XCTAssertEqual(handler.tasks[0].cancelled, 1, "the handler task is cancelled after finishing")
    }

    func testFailureOutcome() {
        let registry = EffectRegistry()
        let handler = ControlledHandler()
        try! registry.register("storage.get", handler)
        let box = EventBox()
        let exec = makeExecutor(registry: registry, box: box)
        exec.submit(Effect(requestId: 1, kind: "storage.get", timeoutMs: 5000, scope: "screen.form"))
        handler.starts[0].1(.failure("not found"))
        XCTAssertEqual(box.events, ["effect_result:1:failure"])
    }

    func testTimeoutProducesSingleTerminalResult() {
        let registry = EffectRegistry()
        let handler = ControlledHandler()
        try! registry.register("http.request", handler)
        let box = EventBox()
        let exec = makeExecutor(registry: registry, box: box)
        exec.submit(Effect(requestId: 3, kind: "http.request", timeoutMs: 40, scope: "screen.network"))
        XCTAssertEqual(box.events.count, 0)
        XCTAssertTrue(waitUntilSync { box.events.count == 1 })
        XCTAssertEqual(box.events, ["effect_result:3:timeout"])
        // A late success after timeout is ignored; still one result.
        handler.starts[0].1(.success())
        XCTAssertEqual(box.events, ["effect_result:3:timeout"])
        XCTAssertEqual(exec.activeCount, 0)
        XCTAssertGreaterThanOrEqual(handler.tasks[0].cancelled, 1)
    }

    func testCancelScopeProducesCancelledAndDropsLateResult() {
        let registry = EffectRegistry()
        let handler = ControlledHandler()
        try! registry.register("http.request", handler)
        try! registry.register("reference.attention", handler)
        let box = EventBox()
        let exec = makeExecutor(registry: registry, box: box)
        exec.submit(Effect(requestId: 1, kind: "http.request", timeoutMs: 5000, scope: "screen.network"))
        exec.submit(Effect(requestId: 2, kind: "reference.attention", timeoutMs: 5000, scope: "app"))
        XCTAssertEqual(exec.activeCount, 2)
        // App scope stays alive; screen.network is gone.
        exec.cancelScopes(notAlive: ["app"])
        XCTAssertEqual(box.events, ["effect_result:1:cancelled"])
        XCTAssertEqual(exec.activeCount, 1)
        // Late completion of the cancelled effect is ignored.
        handler.starts[0].1(.success())
        XCTAssertEqual(box.events, ["effect_result:1:cancelled"])
        // The surviving effect still finishes once.
        handler.starts[1].1(.success())
        XCTAssertEqual(box.events, ["effect_result:1:cancelled", "effect_result:2:success"])
        XCTAssertEqual(exec.activeCount, 0)
    }

    func testCancelAllOnDestroy() {
        let registry = EffectRegistry()
        let handler = ControlledHandler()
        try! registry.register("http.request", handler)
        let box = EventBox()
        let exec = makeExecutor(registry: registry, box: box)
        exec.submit(Effect(requestId: 1, kind: "http.request", timeoutMs: 5000, scope: "app"))
        exec.cancelAll()
        XCTAssertEqual(box.events, ["effect_result:1:cancelled"])
        handler.starts[0].1(.success())
        XCTAssertEqual(box.events, ["effect_result:1:cancelled"])
    }

    func testUnsupportedEffectIsAnErrorNotSilentFallback() {
        let registry = EffectRegistry()
        let box = EventBox()
        let exec = makeExecutor(registry: registry, box: box)
        exec.submit(Effect(requestId: 9, kind: "evil.effect", timeoutMs: 1000, scope: "app"))
        XCTAssertEqual(box.events, ["effect_result:9:failure"])
        XCTAssertEqual(box.diagnostics.count, 1)
        XCTAssertTrue(box.diagnostics[0].contains("evil.effect"))
        XCTAssertTrue(box.diagnostics[0].contains("macos"))
        XCTAssertEqual(exec.activeCount, 0)
    }

    func testDuplicateSubmitIsIgnoredAndReportsDiagnostic() {
        let registry = EffectRegistry()
        let handler = ControlledHandler()
        try! registry.register("http.request", handler)
        let box = EventBox()
        let exec = makeExecutor(registry: registry, box: box)
        let effect = Effect(requestId: 5, kind: "http.request", timeoutMs: 5000, scope: "app")
        exec.submit(effect)
        exec.submit(effect)
        XCTAssertEqual(handler.starts.count, 1)
        XCTAssertEqual(box.diagnostics.count, 1)
        handler.starts[0].1(.success())
        XCTAssertEqual(box.events, ["effect_result:5:success"])
        // Reusing a completed request id is also rejected.
        exec.submit(effect)
        XCTAssertEqual(handler.starts.count, 1)
        XCTAssertEqual(box.events.count, 1)
    }

    func testSynchronousFinishInsideStart() {
        let registry = EffectRegistry()
        try! registry.register("reference.attention", ImmediateSuccessHandler())
        let box = EventBox()
        let exec = makeExecutor(registry: registry, box: box)
        exec.submit(Effect(requestId: 11, kind: "reference.attention", timeoutMs: 5000, scope: "app"))
        XCTAssertEqual(box.events, ["effect_result:11:success"])
        XCTAssertFalse(exec.isActive(11))
    }

    func testRegistryRejectsDuplicateRegistration() {
        let registry = EffectRegistry()
        try! registry.register("http.request", ControlledHandler())
        XCTAssertThrowsError(try registry.register("http.request", ControlledHandler()))
        XCTAssertTrue(registry.contains("http.request"))
        XCTAssertFalse(registry.contains("other"))
    }
}

final class RecoveryPolicyTests: XCTestCase {
    func testTrapRestoresLastSnapshot() {
        var policy = RecoveryPolicy()
        policy.noteHealthy(snapshot: [1, 2, 3])
        XCTAssertEqual(policy.noteTrap(), .restore(snapshot: [1, 2, 3]))
        XCTAssertEqual(policy.trapsSeen, 1)
        XCTAssertNil(policy.badSnapshot)
    }

    func testTrapAgainOnRestoreStartsCleanAndKeepsBadSnapshot() {
        var policy = RecoveryPolicy()
        policy.noteHealthy(snapshot: [9, 9])
        XCTAssertEqual(policy.noteTrap(), .restore(snapshot: [9, 9]))
        XCTAssertEqual(policy.noteTrap(), .startClean(badSnapshot: [9, 9]))
        XCTAssertEqual(policy.badSnapshot, [9, 9])
        XCTAssertNil(policy.lastGoodSnapshot)
    }

    func testHealthyDispatchResetsRetryCounter() {
        var policy = RecoveryPolicy()
        policy.noteHealthy(snapshot: [1])
        XCTAssertEqual(policy.noteTrap(), .restore(snapshot: [1]))
        policy.noteHealthy(snapshot: [2])
        XCTAssertEqual(policy.noteTrap(), .restore(snapshot: [2]), "a healthy run resets the retry counter")
        XCTAssertEqual(policy.trapsSeen, 2)
    }

    func testTrapWithoutSnapshotRestoresNil() {
        var policy = RecoveryPolicy()
        XCTAssertEqual(policy.noteTrap(), .restore(snapshot: nil))
    }

    func testRestoreFailureStartsCleanWithBadSnapshot() {
        var policy = RecoveryPolicy()
        policy.noteHealthy(snapshot: [4, 5])
        _ = policy.noteTrap()
        XCTAssertEqual(policy.noteRestoreFailed(), .startClean(badSnapshot: [4, 5]))
        XCTAssertEqual(policy.badSnapshot, [4, 5])
    }
}

final class ReconcilerTests: XCTestCase {
    private func node(_ id: String, _ kind: NodeKind = .text, text: String = "t") -> Node {
        Node(id: id, kind: kind, props: kind == .text ? Props(["text": .str(text), "style": .str("body")]) : Props(["label": .str(id), "title": .str("T"), "appearance": .str("light")]))
    }

    private func frame(_ seq: UInt64, _ root: Node) -> Frame {
        Frame(version: 1, sequence: seq, root: root, effects: [])
    }

    func testStaleAndEqualSequencesAreDropped() {
        var r = Reconciler()
        let f1 = frame(2, Node(id: "root", kind: .root, props: Props(["title": .str("T"), "appearance": .str("light")]), children: [node("a")]))
        let first = r.apply(f1)
        XCTAssertTrue(first.accepted)
        XCTAssertEqual(first.added.sorted(), ["a", "root"])
        let stale = r.apply(frame(1, f1.root))
        XCTAssertFalse(stale.accepted)
        XCTAssertTrue(stale.stale)
        let equal = r.apply(f1)
        XCTAssertFalse(equal.accepted)
        XCTAssertEqual(r.lastSequence, 2)
    }

    func testDiffsReportAddedRemovedUpdatedAndTypeChange() {
        var r = Reconciler()
        let rootProps = Props(["title": .str("T"), "appearance": .str("light")])
        let f1 = frame(1, Node(id: "root", kind: .root, props: rootProps, children: [node("a"), node("b")]))
        _ = r.apply(f1)
        let f2 = frame(2, Node(id: "root", kind: .root, props: rootProps, children: [node("a", text: "changed"), node("b", .button), node("c")]))
        let update = r.apply(f2)
        XCTAssertTrue(update.accepted)
        XCTAssertEqual(update.updated.sorted(), ["a", "root"], "root's child list changed too")
        XCTAssertEqual(update.typeReplaced, ["b"])
        XCTAssertEqual(update.added, ["c"])
        XCTAssertEqual(update.removed, [])
        let f3 = frame(3, Node(id: "root", kind: .root, props: rootProps, children: []))
        let removal = r.apply(f3)
        XCTAssertEqual(removal.removed.sorted(), ["a", "b", "c"])
        XCTAssertEqual(removal.updated, ["root"])
    }

    func testResetAllowsNewSequenceFromRestartedCore() {
        var r = Reconciler()
        let root = Node(id: "root", kind: .root, props: Props(["title": .str("T"), "appearance": .str("light")]), children: [])
        _ = r.apply(frame(5, root))
        XCTAssertFalse(r.apply(frame(1, root)).accepted)
        r.reset()
        XCTAssertTrue(r.apply(frame(1, root)).accepted)
    }
}
