import XCTest
import Foundation
@testable import SerumKit

final class ABITests: XCTestCase {
    private let views: Set<String> = ["reference.status"]
    private let effects: Set<String> = ["reference.attention"]

    private func makeSession(host: HostInfo = HostInfo(), saved: [UInt8]? = nil) throws -> CoreSession {
        try CoreSession(host: host, savedSnapshot: saved, registeredViews: views, registeredEffects: effects)
    }

    private func text(_ frame: Frame, _ id: String) -> String? {
        frame.find(id)?.props.str("text")
    }

    func testInjectedTrapIsDetectedAndSnapshotRestoresState() throws {
        let session = try makeSession()
        _ = try session.dispatch(.change("f.name", payload: Props(["revision": .u64(1), "text": .str("Ada")])))
        _ = try session.dispatch(.change("f.notify", payload: Props(["checked": .bool(true)])))
        let snapshot = try session.snapshot()

        XCTAssertThrowsError(try session.dispatch(.debugTrap())) { error in
            guard case CoreError.trap(let code, let message, let during) = error else {
                return XCTFail("expected CoreError.trap, got \(error)")
            }
            XCTAssertNotEqual(code, 0, "a trapped call must report a non-zero trap code")
            XCTAssertEqual(during, "serum_dispatch")
            XCTAssertFalse(message.isEmpty, "trap message must be present")
        }
        session.destroy()

        // Restore in a fresh instance: the last snapshot is intact.
        let restored = try makeSession(saved: snapshot)
        let frame = try restored.dispatch(.lifecycle("resume"))
        XCTAssertEqual(text(frame, "f.name"), "Ada")
        XCTAssertEqual(frame.find("f.name")?.props.u64("revision"), 1)
        XCTAssertEqual(frame.find("f.notify")?.props.bool("checked"), true)
        restored.destroy()
    }

    func testTrapPolicyDecidesStartCleanAfterRepeatedTrapOnRestore() throws {
        // Real trap twice with the same saved snapshot: the host policy turns the
        // second trap into a clean start and keeps the bad snapshot.
        let session = try makeSession()
        _ = try session.dispatch(.change("f.name", payload: Props(["revision": .u64(1), "text": .str("Ada")])))
        let badSnapshot = try session.snapshot()
        var policy = RecoveryPolicy()
        policy.noteHealthy(snapshot: badSnapshot)

        XCTAssertThrowsError(try session.dispatch(.debugTrap()))
        XCTAssertEqual(policy.noteTrap(), .restore(snapshot: badSnapshot))
        session.destroy()

        let firstRestore = try makeSession(saved: badSnapshot)
        XCTAssertThrowsError(try firstRestore.dispatch(.debugTrap()))
        XCTAssertEqual(policy.noteTrap(), .startClean(badSnapshot: badSnapshot))
        XCTAssertEqual(policy.badSnapshot, badSnapshot)
        firstRestore.destroy()

        let clean = try makeSession(saved: nil)
        let frame = try clean.dispatch(.lifecycle("resume"))
        XCTAssertEqual(text(frame, "f.name"), "")
        clean.destroy()
    }

    func testSnapshotSchemaV1Migration() throws {
        var v1: [UInt8] = Array("SRSNAP".utf8)
        v1.append(1); v1.append(0) // u16 LE schema version 1
        v1.append(contentsOf: BinaryCodec.encodeProps(Props(["name": .str("Legacy"), "notify": .bool(true)])))
        let session = try makeSession(saved: v1)
        let frame = try session.dispatch(.lifecycle("resume"))
        XCTAssertEqual(text(frame, "f.name"), "Legacy")
        XCTAssertEqual(frame.find("f.name")?.props.u64("revision"), 0)
        XCTAssertEqual(frame.find("f.notify")?.props.bool("checked"), true)
        XCTAssertEqual(frame.find("f.theme")?.props.str("selected"), "system")
        XCTAssertEqual(frame.find("nav")?.props.strs("path"), ["form"])
        session.destroy()
    }

    func testInvalidAndFutureSnapshotsStartClean() throws {
        let junk: [UInt8] = [1, 2, 3, 4, 5]
        let s1 = try makeSession(saved: junk)
        let f1 = try s1.dispatch(.lifecycle("resume"))
        XCTAssertEqual(text(f1, "f.name"), "")
        s1.destroy()

        var future: [UInt8] = Array("SRSNAP".utf8)
        future.append(99); future.append(0)
        future.append(contentsOf: BinaryCodec.encodeProps(Props(["name": .str("Future"), "notify": .bool(true)])))
        let s2 = try makeSession(saved: future)
        let f2 = try s2.dispatch(.lifecycle("resume"))
        XCTAssertEqual(text(f2, "f.name"), "")
        s2.destroy()

        var truncated: [UInt8] = Array("SRSNAP".utf8)
        truncated.append(2); truncated.append(0)
        let s3 = try makeSession(saved: truncated)
        let f3 = try s3.dispatch(.lifecycle("resume"))
        XCTAssertEqual(text(f3, "f.name"), "")
        s3.destroy()
    }

    func testSnapshotV2RoundTripKeepsFormRowsAndTheme() throws {
        let session = try makeSession()
        _ = try session.dispatch(.change("f.name", payload: Props(["revision": .u64(3), "text": .str("Ada")])))
        _ = try session.dispatch(.change("f.notify", payload: Props(["checked": .bool(true)])))
        _ = try session.dispatch(.select("f.theme", key: "dark"))
        _ = try session.dispatch(.select("nav", key: "rows"))
        _ = try session.dispatch(.range("rows.list", first: 200, visible: 15))
        let snap = try session.snapshot()
        XCTAssertEqual(Array(snap.prefix(6)), Array("SRSNAP".utf8))
        XCTAssertEqual(snap[6], 2)
        XCTAssertEqual(snap[7], 0)
        session.destroy()

        let restored = try makeSession(saved: snap)
        let f1 = try restored.dispatch(.lifecycle("resume"))
        XCTAssertEqual(f1.find("rows.list")?.props.u64("count"), 10000)
        XCTAssertEqual(f1.find("rows.list")?.props.u64("first"), 190)
        XCTAssertEqual(f1.find("rows.list")?.props.table("rows")?.count, 35)
        _ = try restored.dispatch(.select("nav", key: "form"))
        let f2 = try restored.dispatch(.focus("f.name"))
        XCTAssertEqual(text(f2, "f.name"), "Ada")
        XCTAssertEqual(f2.find("f.name")?.props.u64("revision"), 3)
        XCTAssertEqual(f2.find("f.notify")?.props.bool("checked"), true)
        XCTAssertEqual(f2.find("f.theme")?.props.str("selected"), "dark")
        restored.destroy()
    }

    func testSecretTokenNeverAppearsInFramesJsonSnapshotsOrInspect() throws {
        let secret = "swift-secret-token"
        let session = try makeSession()
        _ = try session.dispatch(.change("f.token", payload: Props(["revision": .u64(1), "text": .str(secret)])))
        let f1 = try session.dispatch(.focus("f.name"))
        XCTAssertNil(f1.find("f.token")?.props.str("text"), "secure field frames carry no text")
        XCTAssertEqual(f1.find("f.token")?.props.u64("revision"), 1)
        XCTAssertFalse(f1.jsonDump().contains(secret), "host JSON dump must not contain the secret")
        let inspect1 = try session.inspect()
        XCTAssertFalse(inspect1.contains(secret), "core inspect dump must not contain the secret")
        XCTAssertTrue(inspect1.contains("root"))
        let snap1 = try session.snapshot()
        XCTAssertFalse(String(decoding: snap1, as: UTF8.self).contains(secret), "snapshot must not contain the secret")

        let f2 = try session.dispatch(.press("b.save"))
        XCTAssertEqual(f2.effects.map { $0.kind }, ["storage.set", "secret.set"])
        XCTAssertEqual(f2.effects[1].payload.str("key"), "api_token")
        XCTAssertEqual(f2.effects[1].payload.str("value"), secret, "the host receives the secret only in the effect payload")
        let dump2 = f2.jsonDump()
        XCTAssertFalse(dump2.contains(secret))
        XCTAssertTrue(dump2.contains("<redacted>"))
        let snap2 = try session.snapshot()
        XCTAssertFalse(String(decoding: snap2, as: UTF8.self).contains(secret))

        let f3 = try session.dispatch(.focus("f.name"))
        XCTAssertEqual(f3.find("f.token")?.props.u64("revision"), 2, "save clears the secret field by raising the revision")
        XCTAssertNil(f3.find("form.token_note"))
        XCTAssertFalse(f3.jsonDump().contains(secret))
        session.destroy()
    }

    func testLoadEffectResultAppliesSavedProfile() throws {
        let session = try makeSession()
        let f1 = try session.dispatch(.press("b.load"))
        XCTAssertEqual(f1.effects.count, 1)
        XCTAssertEqual(f1.effects[0].kind, "storage.get")
        let req = f1.effects[0].requestId
        let f2 = try session.dispatch(.effectResult(
            requestId: req,
            status: "success",
            result: Props(["value": .str("name=Grace\nnotify=1\ntheme=dark")])
        ))
        XCTAssertEqual(text(f2, "f.name"), "Grace")
        XCTAssertEqual(f2.find("f.name")?.props.u64("revision"), 1)
        XCTAssertEqual(f2.find("f.notify")?.props.bool("checked"), true)
        XCTAssertEqual(f2.find("f.theme")?.props.str("selected"), "dark")
        XCTAssertEqual(text(f2, "form.message"), "Saved profile loaded.")
        session.destroy()
    }

    func testCallsFromSeveralThreadsAreSerializedAndStateStaysCorrect() throws {
        let session = try makeSession()
        _ = try session.dispatch(.change("f.name", payload: Props(["revision": .u64(1), "text": .str("Concurrent")])))
        let lock = NSLock()
        var sequences: [UInt64] = []
        var errors: [String] = []
        DispatchQueue.concurrentPerform(iterations: 8) { worker in
            for i in 0..<25 {
                do {
                    let frame = try session.dispatch(.focus("f.name"))
                    lock.lock()
                    sequences.append(frame.sequence)
                    lock.unlock()
                    _ = (worker, i)
                } catch {
                    lock.lock()
                    errors.append("\(error)")
                    lock.unlock()
                }
            }
        }
        XCTAssertEqual(errors, [])
        XCTAssertEqual(sequences.count, 200)
        XCTAssertEqual(Set(sequences).count, 200, "every dispatch must get its own sequence")
        XCTAssertEqual(sequences.max(), 201)
        let frame = try session.dispatch(.lifecycle("resume"))
        XCTAssertEqual(text(frame, "f.name"), "Concurrent")
        XCTAssertEqual(frame.find("f.name")?.props.u64("revision"), 1)
        session.destroy()
    }

    func testDestroyIsIdempotentAndCallsAfterDestroyFailCleanly() throws {
        let session = try makeSession()
        session.destroy()
        session.destroy()
        XCTAssertFalse(session.isOpen)
        XCTAssertThrowsError(try session.dispatch(.press("b.clear"))) { error in
            guard case CoreError.closed = error else { return XCTFail("expected closed, got \(error)") }
        }
        XCTAssertThrowsError(try session.snapshot())
    }

    func testFileSnapshotStoreRoundTripAndBadSnapshot() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("serum-snapshot-test-\(UUID().uuidString)")
        defer { try? FileManager.default.removeItem(at: dir) }
        let store = FileSnapshotStore(directory: dir)
        XCTAssertNil(store.load())
        store.save([1, 2, 3, 4])
        XCTAssertEqual(store.load(), [1, 2, 3, 4])
        store.save([5, 6])
        XCTAssertEqual(store.load(), [5, 6])
        store.saveBadSnapshot([9, 9, 9])
        XCTAssertEqual(store.load(), [5, 6], "the bad snapshot is kept in a separate file")
        let bad = try Data(contentsOf: store.badSnapshotURL)
        XCTAssertEqual([UInt8](bad), [9, 9, 9])
    }
}
