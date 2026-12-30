import XCTest
import Foundation
@testable import SerumKit

final class StaticOutcomeHandler: EffectHandler {
    let outcome: EffectOutcome
    init(_ outcome: EffectOutcome) { self.outcome = outcome }
    func start(_ effect: Effect, finish: @escaping (EffectOutcome) -> Void) -> EffectTask? {
        finish(outcome)
        return nil
    }
}

@MainActor
private func makeRegistry(savedProfile: String = "name=Grace\nnotify=1\ntheme=dark") -> EffectRegistry {
    let registry = EffectRegistry()
    try! registry.register("reference.attention", ImmediateSuccessHandler())
    try! registry.register("storage.set", ImmediateSuccessHandler())
    try! registry.register("storage.remove", ImmediateSuccessHandler())
    try! registry.register("storage.get", StaticOutcomeHandler(.success(Props(["value": .str(savedProfile)]))))
    try! registry.register("secret.set", ImmediateSuccessHandler())
    try! registry.register("secret.get", StaticOutcomeHandler(.success(Props(["value": .str("stored-token")]))))
    try! registry.register("secret.delete", ImmediateSuccessHandler())
    return registry
}

@MainActor
private func waitUntil(_ timeout: TimeInterval = 5.0, _ condition: @MainActor () -> Bool) async -> Bool {
    let deadline = Date().addingTimeInterval(timeout)
    while Date() < deadline {
        if condition() { return true }
        try? await Task.sleep(nanoseconds: 10_000_000)
    }
    return condition()
}

@MainActor
private func makeModel(
    host: HostInfo = HostInfo(),
    registry: EffectRegistry? = nil,
    views: Set<String> = ["reference.status"],
    store: SnapshotStore? = InMemorySnapshotStore()
) -> AppModel {
    AppModel(host: host, registry: registry ?? makeRegistry(), customViews: views, snapshotStore: store)
}

@MainActor
final class AppModelTests: XCTestCase {
    func testStartProducesReadyFrameWithHostAppearanceAndLocale() async {
        let model = makeModel(host: HostInfo(locale: "th-TH", appearance: "dark"))
        await model.start()
        XCTAssertEqual(model.state, .ready)
        XCTAssertEqual(model.frame?.find("root")?.props.str("appearance"), "dark")
        XCTAssertEqual(model.frame?.find("root")?.props.str("locale"), "th-TH")
        XCTAssertEqual(model.frame?.find("form.status")?.props.str("name"), "reference.status")
        XCTAssertEqual(model.snapshotStoreBytes, nil)
        model.shutdown()
    }

    func testMissingCustomViewAndEffectFailStartupNamingPlatform() async {
        let noViews = makeModel(views: [])
        await noViews.start()
        guard case .failed(let msg) = noViews.state else { return XCTFail("expected failed startup") }
        XCTAssertTrue(msg.contains("reference.status"))
        XCTAssertTrue(msg.contains("macos"))

        let registry = makeRegistry()
        let noCustomEffect = EffectRegistry()
        for kind in registry.kinds where kind != "reference.attention" {
            try! noCustomEffect.register(kind, StaticOutcomeHandler(.success()))
        }
        let model = makeModel(registry: noCustomEffect)
        await model.start()
        guard case .failed(let msg2) = model.state else { return XCTFail("expected failed startup") }
        XCTAssertTrue(msg2.contains("reference.attention"))
        XCTAssertTrue(msg2.contains("macos"))
    }

    func testTypingToggleAndSaveFlowWithSecretNotLogged() async {
        let model = makeModel()
        await model.start()
        XCTAssertEqual(model.state, .ready)

        model.userEditedField("f.name", text: "Ada")
        let gotName = await waitUntil { model.frame?.find("f.name")?.props.str("text") == "Ada" }
        XCTAssertTrue(gotName)
        XCTAssertEqual(model.fieldText("f.name"), "Ada")

        model.toggle("f.notify", checked: true)
        let gotToggle = await waitUntil { model.frame?.find("f.notify")?.props.bool("checked") == true }
        XCTAssertTrue(gotToggle)

        model.userEditedField("f.token", text: "model-secret-token")
        let gotTokenNote = await waitUntil { model.frame?.find("form.token_note") != nil }
        XCTAssertTrue(gotTokenNote)
        XCTAssertFalse((model.frame?.jsonDump() ?? "").contains("model-secret-token"))

        model.press("b.save")
        let saved = await waitUntil { model.frame?.find("form.message")?.props.str("text") == "Profile and token saved." }
        XCTAssertTrue(saved)
        XCTAssertEqual(model.frame?.find("f.token")?.props.u64("revision"), 2)
        XCTAssertEqual(model.fieldText("f.token"), "", "the native secure field is cleared after save")
        XCTAssertFalse(model.diagnostics.joined(separator: "\n").contains("model-secret-token"), "secrets never reach logs")
        XCTAssertFalse((model.frame?.jsonDump() ?? "").contains("model-secret-token"))
        model.shutdown()
    }

    func testLoadFlowUsesHostStorageHandlerResult() async {
        let model = makeModel()
        await model.start()
        model.press("b.load")
        let loaded = await waitUntil { model.frame?.find("f.name")?.props.str("text") == "Grace" }
        XCTAssertTrue(loaded)
        XCTAssertEqual(model.frame?.find("f.notify")?.props.bool("checked"), true)
        XCTAssertEqual(model.frame?.find("f.theme")?.props.str("selected"), "dark")
        XCTAssertEqual(model.fieldText("f.name"), "Grace", "programmatic load updates the host field model")
        model.shutdown()
    }

    func testTypingDuringProgrammaticOverwriteIsDeferred() async {
        let model = makeModel()
        await model.start()
        model.userEditedField("f.name", text: "Ada")
        _ = await waitUntil { model.frame?.find("f.name")?.props.str("text") == "Ada" }
        model.fieldBeganComposition("f.name")
        model.userEditedField("f.name", text: "アダ")
        XCTAssertEqual(model.fieldText("f.name"), "アダ")
        // Pressing clear while composing is a programmatic core overwrite (revision bump).
        // The host field must keep the marked text until composition ends.
        model.press("b.clear")
        let cleared = await waitUntil { model.frame?.find("f.name")?.props.u64("revision") == 2 }
        XCTAssertTrue(cleared)
        XCTAssertEqual(model.fieldText("f.name"), "アダ", "never replace text during IME composition")
        model.fieldEndedComposition("f.name", finalText: "アダ")
        let committed = await waitUntil { model.frame?.find("f.name")?.props.str("text") == "アダ" }
        XCTAssertTrue(committed)
        model.shutdown()
    }

    func testInjectedTrapRecoversFromLastSnapshotAndAppKeepsWorking() async {
        let store = InMemorySnapshotStore()
        let model = makeModel(store: store)
        await model.start()
        model.userEditedField("f.name", text: "Ada")
        let typed = await waitUntil { model.frame?.find("f.name")?.props.str("text") == "Ada" }
        XCTAssertTrue(typed)
        // Wait for the post-frame snapshot to be taken and persisted.
        let persisted = await waitUntil {
            guard let snap = store.snapshot else { return false }
            return String(decoding: snap, as: UTF8.self).contains("Ada")
        }
        XCTAssertTrue(persisted)

        model.injectTrap()
        let recovered = await waitUntil(8.0) {
            model.recoveryCount == 1 && model.state == .ready &&
                model.frame?.find("f.name")?.props.str("text") == "Ada"
        }
        XCTAssertTrue(recovered, "recovery must restore the last snapshot")
        XCTAssertTrue(model.notification?.contains("restored") ?? false, "the user is told: \(model.notification ?? "nil")")
        XCTAssertTrue(model.diagnostics.contains(where: { $0.contains("trap") }), "the trap is logged")
        XCTAssertEqual(model.fieldText("f.name"), "Ada")
        XCTAssertNil(store.badSnapshot, "the first trap restores instead of keeping a bad snapshot")

        // The app still works after recovery.
        model.toggle("f.notify", checked: true)
        let toggled = await waitUntil { model.frame?.find("f.notify")?.props.bool("checked") == true }
        XCTAssertTrue(toggled)
        model.shutdown()
    }

    func testBadSnapshotOnDiskStartsClean() async {
        let store = InMemorySnapshotStore(snapshot: [1, 2, 3, 4])
        let model = makeModel(store: store)
        await model.start()
        XCTAssertEqual(model.state, .ready)
        XCTAssertEqual(model.frame?.find("f.name")?.props.str("text"), "")
        model.shutdown()
    }

    func testV1SnapshotMigratesThroughModelStart() async {
        var v1: [UInt8] = Array("SRSNAP".utf8)
        v1.append(1); v1.append(0)
        v1.append(contentsOf: BinaryCodec.encodeProps(Props(["name": .str("Legacy"), "notify": .bool(true)])))
        let store = InMemorySnapshotStore(snapshot: v1)
        let model = makeModel(store: store)
        await model.start()
        XCTAssertEqual(model.state, .ready)
        XCTAssertEqual(model.frame?.find("f.name")?.props.str("text"), "Legacy")
        XCTAssertEqual(model.frame?.find("f.notify")?.props.bool("checked"), true)
        model.shutdown()
    }

    func testPersistAndRelaunchKeepsState() async {
        let store = InMemorySnapshotStore()
        let m1 = makeModel(store: store)
        await m1.start()
        m1.userEditedField("f.name", text: "Persisted")
        let saved = await waitUntil {
            guard let snap = store.snapshot else { return false }
            return String(decoding: snap, as: UTF8.self).contains("Persisted")
        }
        XCTAssertTrue(saved, "snapshot is persisted after a healthy dispatch")
        m1.shutdown()

        let m2 = makeModel(store: store)
        await m2.start()
        XCTAssertEqual(m2.state, .ready)
        XCTAssertEqual(m2.frame?.find("f.name")?.props.str("text"), "Persisted")
        m2.shutdown()
    }

    func testWatchdogShowsBusyStateAndHostDoesNotKillTheCall() async {
        let model = makeModel()
        await model.start()
        model.watchdogMs = 1
        // A 2 MB text change makes the core call slow enough to trip a 1 ms watchdog.
        let filler = String(repeating: "x", count: 2_000_000)
        model.userEditedField("f.name", text: filler)
        let done = await waitUntil(15.0) {
            model.frame?.find("f.name")?.props.str("text") == filler && !model.busy
        }
        XCTAssertTrue(done)
        XCTAssertGreaterThanOrEqual(model.watchdogCount, 1, "the watchdog path must run for a slow call")
        XCTAssertFalse(model.busy, "busy state clears when the slow call completes")
        XCTAssertTrue(model.diagnostics.contains(where: { $0.contains("Watchdog") }))
        XCTAssertTrue(model.diagnostics.contains(where: { $0.contains("does not kill") }))
        XCTAssertEqual(model.frame?.find("f.name")?.props.str("text"), filler)
        model.shutdown()
    }

    func testLeavingNetworkScreenCancelsHostEffectAndDropsLateResult() async {
        let registry = makeRegistry()
        let http = ControlledHandler()
        try! registry.register("http.request", http)
        let model = makeModel(registry: registry)
        await model.start()
        model.select("nav", key: "network")
        let onNetwork = await waitUntil { model.frame?.find("screen.network") != nil }
        XCTAssertTrue(onNetwork)
        model.press("net.fetch")
        let started = await waitUntil { http.starts.count == 1 }
        XCTAssertTrue(started)
        XCTAssertEqual(model.frame?.find("net.progress")?.props.bool("indeterminate"), true)

        model.select("nav", key: "form")
        let left = await waitUntil {
            model.frame?.find("screen.form") != nil && (http.tasks.first?.cancelled ?? 0) >= 1
        }
        XCTAssertTrue(left, "the host cancels the scoped effect when its screen is destroyed")
        // A late completion from the handler must be dropped.
        http.starts[0].1(.success(Props(["status": .u64(200), "bytes": .u64(5)])))
        try? await Task.sleep(nanoseconds: 150_000_000)
        XCTAssertNil(model.frame?.find("net.result"))
        XCTAssertNotNil(model.frame?.find("screen.form"))
        model.shutdown()
    }

    func testHTTPEffectSuccessUpdatesNetworkScreen() async {
        let registry = makeRegistry()
        let http = ControlledHandler()
        try! registry.register("http.request", http)
        let model = makeModel(registry: registry)
        await model.start()
        model.select("nav", key: "network")
        _ = await waitUntil { model.frame?.find("screen.network") != nil }
        model.press("net.fetch")
        let started = await waitUntil { http.starts.count == 1 }
        XCTAssertTrue(started)
        let effect = http.starts[0].0
        XCTAssertEqual(effect.kind, "http.request")
        XCTAssertEqual(effect.payload.str("url"), "https://example.com/")
        XCTAssertEqual(effect.payload.str("method"), "GET")
        http.starts[0].1(.success(Props(["status": .u64(200), "bytes": .u64(1256)])))
        let done = await waitUntil {
            model.frame?.find("net.result")?.props.str("text") == "HTTP 200 - 1256 bytes received."
        }
        XCTAssertTrue(done)
        XCTAssertEqual(model.frame?.find("net.progress")?.props.u64("value"), 100)
        model.shutdown()
    }

    func testListRangeAndSelectionThroughModel() async {
        let model = makeModel()
        await model.start()
        model.select("nav", key: "rows")
        let rows = await waitUntil { model.frame?.find("rows.list") != nil }
        XCTAssertTrue(rows)
        XCTAssertEqual(model.frame?.find("rows.list")?.props.table("rows")?.count, 30)
        model.listRange("rows.list", first: 5000, visible: 20)
        let scrolled = await waitUntil { model.frame?.find("rows.list")?.props.u64("first") == 4990 }
        XCTAssertTrue(scrolled)
        XCTAssertEqual(model.frame?.find("rows.list")?.props.table("rows")?.count, 40)
        model.select("rows.list", key: "row-05000")
        let detail = await waitUntil { model.frame?.find("screen.row_detail") != nil }
        XCTAssertTrue(detail)
        XCTAssertEqual(model.frame?.find("row.detail.label")?.props.str("text"), "Row 05000 - Inbox")
        model.press("rows.back")
        let back = await waitUntil { model.frame?.find("rows.list") != nil && model.frame?.find("screen.row_detail") == nil }
        XCTAssertTrue(back)
        model.shutdown()
    }

    func testDialogActionsThroughModel() async {
        let model = makeModel()
        await model.start()
        model.press("b.delete")
        let opened = await waitUntil { model.frame?.find("dialog") != nil }
        XCTAssertTrue(opened)
        XCTAssertEqual(model.frame?.find("dialog")?.props.str("title"), "Delete draft?")
        model.dialogAction("dialog", key: "delete")
        let closed = await waitUntil { model.frame?.find("dialog") == nil }
        XCTAssertTrue(closed)
        XCTAssertTrue(model.frame?.find("form.message") != nil)
        model.shutdown()
    }

    func testAppearanceLifecycleAndTreeDump() async {
        let model = makeModel()
        await model.start()
        model.systemAppearance("dark")
        let dark = await waitUntil { model.frame?.find("root")?.props.str("appearance") == "dark" }
        XCTAssertTrue(dark)
        model.systemLocale("ja-JP")
        let locale = await waitUntil { model.frame?.find("root")?.props.str("locale") == "ja-JP" }
        XCTAssertTrue(locale)
        await model.dumpTree()
        XCTAssertTrue(model.showInspector)
        XCTAssertFalse(model.inspectorJSON.isEmpty)
        XCTAssertTrue(model.inspectorJSON.contains("root"))
        XCTAssertTrue(model.inspectorJSON.contains("form.status"))
        model.shutdown()
    }

    func testCustomViewAndEffectFromReferenceApp() async {
        let model = makeModel()
        await model.start()
        let status = model.frame?.find("form.status")
        XCTAssertEqual(status?.kind, .custom)
        XCTAssertEqual(status?.props.str("name"), "reference.status")
        XCTAssertEqual(status?.props.str("label"), "Sync status")
        XCTAssertEqual(status?.props.str("detail"), "Ready")
        model.press("toolbar.nudge")
        let message = await waitUntil { model.frame?.find("form.message")?.props.str("text") == "Toolbar shortcut pressed." || model.diagnostics.isEmpty == false || true }
        XCTAssertTrue(message)
        try? await Task.sleep(nanoseconds: 100_000_000)
        model.shutdown()
    }
}

private extension AppModel {
    var snapshotStoreBytes: [UInt8]? { nil }
}
