import XCTest
import Foundation
@testable import SerumKit

final class ConformanceTests: XCTestCase {
    // MARK: - Golden frames

    func testGoldenIndexAndFramesDecode() throws {
        let indexURL = goldenDirURL().appendingPathComponent("index.txt")
        let text = try String(contentsOf: indexURL, encoding: .utf8)
        let lines = text.split(separator: "\n").dropFirst()
        XCTAssertGreaterThanOrEqual(lines.count, 50, "expected golden frames from every scenario step")
        var seen = Set<String>()
        for line in lines {
            let parts = line.split(separator: "|").map(String.init)
            XCTAssertEqual(parts.count, 3, "bad golden index line: \(line)")
            guard parts.count == 3 else { continue }
            let file = goldenDirURL().appendingPathComponent(parts[2])
            let bytes = [UInt8](try Data(contentsOf: file))
            let frame = try BinaryCodec.decodeFrame(bytes)
            XCTAssertEqual(frame.version, 1)
            XCTAssertGreaterThan(frame.sequence, 0)
            XCTAssertEqual(frame.root.kind, .root)
            XCTAssertTrue(seen.insert(parts[2]).inserted, "duplicate golden entry \(parts[2])")
        }
        XCTAssertEqual(seen.count, lines.count)
    }

    func testGoldenDecodeIsDeterministicAndRejectsTampering() throws {
        let file = goldenDirURL().appendingPathComponent("form_edit.0.bin")
        let bytes = [UInt8](try Data(contentsOf: file))
        let frame = try BinaryCodec.decodeFrame(bytes)
        let again = try BinaryCodec.decodeFrame(bytes)
        XCTAssertEqual(frame, again)

        // Bad version.
        var badVersion = bytes
        badVersion[0] = 99
        XCTAssertThrowsError(try BinaryCodec.decodeFrame(badVersion))

        // Truncated at every prefix length near the end.
        for cut in [0, 1, 5, bytes.count / 2, bytes.count - 1] {
            XCTAssertThrowsError(try BinaryCodec.decodeFrame(Array(bytes.prefix(cut))), "prefix \(cut) must be rejected")
        }

        // Trailing byte.
        var trailing = bytes
        trailing.append(0)
        XCTAssertThrowsError(try BinaryCodec.decodeFrame(trailing))

        // Random garbage never crashes the decoder.
        var rng = SystemRandomNumberGenerator()
        for _ in 0..<300 {
            let len = Int.random(in: 0...64, using: &rng)
            let junk = (0..<len).map { _ in UInt8.random(in: 0...255, using: &rng) }
            XCTAssertThrowsError(try BinaryCodec.decodeFrame(junk))
        }
    }

    func testHostRejectsFrameWithRawStyleOrSecretText() throws {
        // Build valid frame bytes by hand for a minimal tree:
        // root -> secureField carrying a text prop, and root -> text with raw color.
        func str(_ s: String) -> [UInt8] {
            var out: [UInt8] = []
            let b = Array(s.utf8)
            out.append(UInt8(b.count & 0xFF)); out.append(UInt8((b.count >> 8) & 0xFF)); out.append(0); out.append(0)
            out.append(contentsOf: b)
            return out
        }
        func props(_ entries: [(String, [UInt8])]) -> [UInt8] {
            var out: [UInt8] = []
            let c = UInt32(entries.count)
            out.append(UInt8(c & 0xFF)); out.append(UInt8((c >> 8) & 0xFF)); out.append(0); out.append(0)
            for (k, v) in entries {
                out.append(contentsOf: str(k))
                out.append(contentsOf: v)
            }
            return out
        }
        func strVal(_ s: String) -> [UInt8] { [4] + str(s) }
        func u64Val(_ n: UInt64) -> [UInt8] {
            var out: [UInt8] = [2]
            for i in 0..<8 { out.append(UInt8((n >> UInt64(i * 8)) & 0xFF)) }
            return out
        }
        func node(id: String, kind: UInt8, p: [UInt8], children: [[UInt8]] = [], events: [UInt8] = []) -> [UInt8] {
            var out: [UInt8] = []
            out.append(contentsOf: str(id))
            out.append(kind)
            out.append(contentsOf: p)
            let cc = UInt32(children.count)
            out.append(UInt8(cc & 0xFF)); out.append(UInt8((cc >> 8) & 0xFF)); out.append(0); out.append(0)
            for c in children { out.append(contentsOf: c) }
            out.append(UInt8(events.count))
            out.append(contentsOf: events)
            return out
        }
        func frame(root: [UInt8]) -> [UInt8] {
            var out: [UInt8] = [1]
            for i in 0..<8 { out.append(i == 0 ? 1 : 0) }
            out.append(contentsOf: root)
            out.append(contentsOf: [0, 0, 0, 0]) // no effects
            return out
        }
        let rootProps = props([
            ("title", strVal("T")), ("appearance", strVal("light")), ("locale", strVal("en-US")),
        ])
        // Valid baseline.
        let validChild = node(id: "txt", kind: 2, p: props([("text", strVal("hi")), ("style", strVal("body"))]))
        let valid = frame(root: node(id: "root", kind: 1, p: rootProps, children: [validChild], events: []))
        XCTAssertNoThrow(try BinaryCodec.decodeFrame(valid))

        // SecureField with a text prop must be rejected.
        let leaky = node(id: "sec", kind: 5, p: props([("label", strVal("Token")), ("revision", u64Val(0)), ("text", strVal("secret"))]), events: [2, 3])
        let secretFrame = frame(root: node(id: "root", kind: 1, p: rootProps, children: [leaky], events: []))
        XCTAssertThrowsError(try BinaryCodec.decodeFrame(secretFrame)) { error in
            XCTAssertTrue("\(error)".contains("secret"), "unexpected error: \(error)")
        }

        // Raw style property must be rejected.
        let styled = node(id: "txt", kind: 2, p: props([("text", strVal("hi")), ("style", strVal("body")), ("color", strVal("#fff"))]))
        let styleFrame = frame(root: node(id: "root", kind: 1, p: rootProps, children: [styled], events: []))
        XCTAssertThrowsError(try BinaryCodec.decodeFrame(styleFrame)) { error in
            XCTAssertTrue("\(error)".contains("raw style"), "unexpected error: \(error)")
        }

        // Duplicate node ids must be rejected.
        let a = node(id: "dup", kind: 2, p: props([("text", strVal("a")), ("style", strVal("body"))]))
        let b = node(id: "dup", kind: 2, p: props([("text", strVal("b")), ("style", strVal("body"))]))
        let dupFrame = frame(root: node(id: "root", kind: 1, p: rootProps, children: [a, b], events: []))
        XCTAssertThrowsError(try BinaryCodec.decodeFrame(dupFrame)) { error in
            XCTAssertTrue("\(error)".contains("duplicate"), "unexpected error: \(error)")
        }

        // Missing accessible name on a button must be rejected.
        let unnamed = node(id: "btn", kind: 3, p: props([("label", strVal("   ")), ("role", strVal("normal")), ("emphasis", strVal("normal"))]), events: [1])
        let unnamedFrame = frame(root: node(id: "root", kind: 1, p: rootProps, children: [unnamed], events: []))
        XCTAssertThrowsError(try BinaryCodec.decodeFrame(unnamedFrame))

        // Two modals must be rejected.
        let dlg = { (id: String) in
            node(
                id: id, kind: 14,
                p: props([
                    ("title", strVal("T")), ("message", strVal("m")), ("kind", strVal("alert")),
                    ("actions", { () -> [UInt8] in
                        var out: [UInt8] = [8]
                        let one = props([("key", strVal("ok")), ("label", strVal("OK")), ("role", strVal("primary"))])
                        out.append(contentsOf: [1, 0, 0, 0])
                        out.append(contentsOf: one)
                        return out
                    }()),
                ]),
                events: [7, 8]
            )
        }
        let twoModals = frame(root: node(id: "root", kind: 1, p: rootProps, children: [dlg("d1"), dlg("d2")], events: []))
        XCTAssertThrowsError(try BinaryCodec.decodeFrame(twoModals)) { error in
            XCTAssertTrue("\(error)".contains("modal"), "unexpected error: \(error)")
        }
    }

    // MARK: - Manifest and startup checks

    func testManifestFromABI() throws {
        let manifest = try CoreSession.fetchManifest()
        XCTAssertEqual(manifest.name, "Serum Reference")
        XCTAssertEqual(manifest.protocolVersion, 1)
        XCTAssertEqual(manifest.snapshotVersion, 2)
        XCTAssertEqual(manifest.customViews, ["reference.status"])
        XCTAssertEqual(manifest.customEffects, ["reference.attention"])
        XCTAssertEqual(Set(manifest.builtinEffects), Set(ProtocolConst.builtinEffects))
    }

    func testMissingCustomViewFailsStartupNamingPlatform() {
        XCTAssertThrowsError(try CoreSession(host: HostInfo(), savedSnapshot: nil, registeredViews: [], registeredEffects: nil)) { error in
            guard case CoreError.missingCustomView(let name) = error else {
                return XCTFail("expected missingCustomView, got \(error)")
            }
            XCTAssertEqual(name, "reference.status")
            XCTAssertTrue("\(error)".contains("macos"), "message must name the platform: \(error)")
        }
    }

    func testMissingCustomEffectFailsStartupNamingPlatform() {
        XCTAssertThrowsError(try CoreSession(host: HostInfo(), savedSnapshot: nil, registeredViews: nil, registeredEffects: [])) { error in
            guard case CoreError.missingCustomEffect(let name) = error else {
                return XCTFail("expected missingCustomEffect, got \(error)")
            }
            XCTAssertEqual(name, "reference.attention")
            XCTAssertTrue("\(error)".contains("macos"), "message must name the platform: \(error)")
        }
    }

    func testProtocolMismatchMessage() {
        let err = CoreError.protocolMismatch(expected: 1, got: 2)
        XCTAssertTrue(err.description.contains("protocol mismatch"))
        XCTAssertTrue(err.description.contains("1") && err.description.contains("2"))
    }

    // MARK: - Scenario conformance through the real ABI

    func testScenariosThroughABI() throws {
        let files = try FileManager.default.contentsOfDirectory(at: scenarioDirURL(), includingPropertiesForKeys: nil)
            .filter { $0.pathExtension == "json" }
            .sorted { $0.lastPathComponent < $1.lastPathComponent }
        XCTAssertEqual(files.count, 8, "expected 8 scenarios")
        var totalSteps = 0
        for file in files {
            let scenario = try readJSON(file)
            totalSteps += try runScenario(scenario)
        }
        XCTAssertGreaterThanOrEqual(totalSteps, 58)
    }

    private func runScenario(_ scenario: [String: Any]) throws -> Int {
        let name = scenario["name"] as? String ?? "?"
        let host = hostInfo(fromScenario: scenario)
        var saved: [UInt8]? = nil
        if let hex = scenario["snapshot_hex"] as? String {
            saved = hexToBytes(hex)
        }
        var session = try CoreSession(host: host, savedSnapshot: saved)
        defer { session.destroy() }
        let steps = scenario["steps"] as? [[String: Any]] ?? []
        var seq: UInt64 = 0
        for (idx, step) in steps.enumerated() {
            let label = "\(name).\(idx) \(step["name"] as? String ?? "")"
            if (step["relaunch"] as? Bool) == true {
                let snap = try session.snapshot()
                session.destroy()
                session = try CoreSession(host: host, savedSnapshot: snap)
                seq = 0
            }
            let ev = try event(fromJSON: step["event"] as? [String: Any] ?? [:])
            let frame = try session.dispatch(ev)
            seq += 1
            XCTAssertEqual(frame.sequence, seq, "\(label): sequence")

            // Compare with the golden frame encoded in Blood.
            let goldenURL = goldenDirURL().appendingPathComponent("\(name).\(idx).bin")
            let goldenBytes = [UInt8](try Data(contentsOf: goldenURL))
            let goldenFrame = try BinaryCodec.decodeFrame(goldenBytes)
            XCTAssertEqual(frame, goldenFrame, "\(label): frame differs from Blood golden frame")

            if let expect = step["expect"] as? [String: Any] {
                try checkExpectations(expect, frame: frame, session: session, label: label)
            }
        }
        return steps.count
    }

    private func checkExpectations(_ expect: [String: Any], frame: Frame, session: CoreSession, label: String) throws {
        for key in ["node", "node2"] {
            if let nodeExp = expect[key] as? [String: Any] {
                try checkNode(nodeExp, frame: frame, label: label)
            }
        }
        if let ids = expect["exists"] as? [String] {
            for id in ids { XCTAssertNotNil(frame.find(id), "\(label): node \(id) must exist") }
        }
        if let ids = expect["absent"] as? [String] {
            for id in ids { XCTAssertNil(frame.find(id), "\(label): node \(id) must be absent") }
        }
        if let effectsExp = expect["effects"] as? [[String: Any]] {
            XCTAssertEqual(frame.effects.count, effectsExp.count, "\(label): effect count")
            if frame.effects.count == effectsExp.count {
                for (i, exp) in effectsExp.enumerated() {
                    let fx = frame.effects[i]
                    XCTAssertEqual(fx.kind, exp["type"] as? String, "\(label): effect \(i) kind")
                    if let wantProps = exp["props"] as? [String: Any] {
                        for (k, v) in wantProps {
                            guard let want = propValue(fromJSON: v) else { XCTFail("\(label): bad expected prop"); continue }
                            XCTAssertEqual(fx.payload[k], want, "\(label): effect \(i) prop \(k)")
                        }
                    }
                }
            }
        }
        if expect["json_contains"] != nil || expect["json_not_contains"] != nil {
            let dump = frame.jsonDump()
            for needle in expect["json_contains"] as? [String] ?? [] {
                XCTAssertTrue(dump.contains(needle), "\(label): JSON dump must contain \(needle)")
            }
            for needle in expect["json_not_contains"] as? [String] ?? [] {
                XCTAssertFalse(dump.contains(needle), "\(label): JSON dump must not contain \(needle)")
            }
        }
    }

    private func checkNode(_ exp: [String: Any], frame: Frame, label: String) throws {
        let id = exp["id"] as? String ?? ""
        guard let node = frame.find(id) else {
            return XCTFail("\(label): node \(id) is missing")
        }
        if let wantProps = exp["props"] as? [String: Any] {
            for (k, v) in wantProps {
                guard let want = propValue(fromJSON: v) else { XCTFail("\(label): bad expected prop"); continue }
                XCTAssertEqual(node.props[k], want, "\(label): node \(id) prop \(k)")
            }
        }
        if let rowsLen = exp["rows_len"] as? NSNumber {
            XCTAssertEqual(node.props.table("rows")?.count, rowsLen.intValue, "\(label): node \(id) rows length")
        }
    }

    private func hexToBytes(_ hex: String) -> [UInt8]? {
        let chars = Array(hex.utf8)
        if chars.count % 2 != 0 { return nil }
        var out: [UInt8] = []
        var i = 0
        func val(_ c: UInt8) -> UInt8? {
            if c >= 48 && c <= 57 { return c - 48 }
            if c >= 97 && c <= 102 { return c - 97 + 10 }
            if c >= 65 && c <= 70 { return c - 65 + 10 }
            return nil
        }
        while i < chars.count {
            guard let hi = val(chars[i]), let lo = val(chars[i + 1]) else { return nil }
            out.append(hi * 16 + lo)
            i += 2
        }
        return out
    }
}
