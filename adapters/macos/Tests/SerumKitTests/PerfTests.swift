import XCTest
import Foundation
import Darwin
@testable import SerumKit

/// Budgets N1, N4 and N5 measured on this host. N2/N3 depend on an on-screen
/// run loop and are measured separately (see docs/perf.md).
final class PerfTests: XCTestCase {
    private let views: Set<String> = ["reference.status"]
    private let effects: Set<String> = ["reference.attention"]

    private func makeSession() throws -> CoreSession {
        try CoreSession(host: HostInfo(), savedSnapshot: nil, registeredViews: views, registeredEffects: effects)
    }

    private static func nowNs() -> UInt64 {
        DispatchTime.now().uptimeNanoseconds
    }

    private static func percentile(_ sorted: [Double], _ p: Double) -> Double {
        if sorted.isEmpty { return 0 }
        let idx = min(sorted.count - 1, Int((Double(sorted.count - 1) * p).rounded(.up)))
        return sorted[idx]
    }

    private static func residentBytes() -> UInt64 {
        var info = mach_task_basic_info()
        var count = mach_msg_type_number_t(MemoryLayout<mach_task_basic_info>.size / MemoryLayout<natural_t>.size)
        let kr = withUnsafeMutablePointer(to: &info) { ptr -> kern_return_t in
            ptr.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { intPtr in
                task_info(mach_task_self_, task_flavor_t(MACH_TASK_BASIC_INFO), intPtr, &count)
            }
        }
        return kr == KERN_SUCCESS ? UInt64(info.resident_size) : 0
    }

    func testN1DispatchPlusEncodeOn200PlusNodeScreen() throws {
        let session = try makeSession()
        defer { session.destroy() }
        // The lab screen has more than 200 nodes.
        let lab = try session.dispatch(.select("nav", key: "lab"))
        let labNode = try XCTUnwrap(lab.find("screen.lab"))
        // Count all nodes in the frame.
        func count(_ n: Node) -> Int { 1 + n.children.reduce(0) { $0 + count($1) } }
        let nodes = count(lab.root)
        XCTAssertGreaterThanOrEqual(nodes, 200, "lab screen must have at least 200 nodes")
        XCTAssertEqual(labNode.children.count, 21)

        // Warm up.
        for _ in 0..<50 { _ = try session.dispatch(.lifecycle("tick")) }
        var samples: [Double] = []
        let iterations = 500
        for _ in 0..<iterations {
            let t0 = Self.nowNs()
            let frame = try session.dispatch(.lifecycle("tick"))
            let elapsed = Double(Self.nowNs() - t0) / 1_000_000.0
            XCTAssertEqual(frame.root.nodeCount, nodes)
            samples.append(elapsed)
        }
        let sorted = samples.sorted()
        let p50 = Self.percentile(sorted, 0.50)
        let p95 = Self.percentile(sorted, 0.95)
        let maxMs = sorted.last ?? 0
        print(String(format: "PERF N1 nodes=%d iterations=%d p50=%.3fms p95=%.3fms max=%.3fms budget=4.000ms", nodes, iterations, p50, p95, maxMs))
        XCTAssertLessThan(p95, 4.0, "N1: dispatch plus encode p95 must be under 4 ms")
    }

    func testN4ColdStartToFirstScreen() throws {
        var samples: [Double] = []
        for _ in 0..<15 {
            let t0 = Self.nowNs()
            let session = try makeSession()
            _ = try session.dispatch(.lifecycle("start"))
            let elapsed = Double(Self.nowNs() - t0) / 1000.0 // microseconds
            samples.append(elapsed)
            session.destroy()
        }
        let sorted = samples.sorted()
        let medianUs = Self.percentile(sorted, 0.50)
        let p95Us = Self.percentile(sorted, 0.95)
        print(String(format: "PERF N4 cold_start median=%.2fms p95=%.2fms budget=1000.000ms", medianUs / 1000.0, p95Us / 1000.0))
        XCTAssertLessThan(p95Us / 1000.0, 1000.0, "N4: cold start to first screen must be under 1 s")
    }

    func testN5NoContinuingMemoryGrowthOver10000Dispatches() throws {
        let session = try makeSession()
        defer { session.destroy() }
        _ = try session.dispatch(.lifecycle("start"))
        // Warm up caches and allocator arenas.
        for i in 0..<600 {
            _ = try session.dispatch(i % 2 == 0 ? .change("f.notify", payload: Props(["checked": .bool(true)])) : .focus("f.name"))
        }
        // Take a snapshot every 1000 dispatches and keep the largest to compare.
        var baseline = Self.residentBytes()
        var mid = baseline
        var peak = baseline
        for i in 0..<10000 {
            let ev: Event = (i % 3 == 0)
                ? .change("f.notify", payload: Props(["checked": .bool(i % 2 == 0)]))
                : ((i % 3 == 1) ? .focus("f.name") : .submit("f.name"))
            _ = try session.dispatch(ev)
            if i == 5000 {
                mid = Self.residentBytes()
            }
            if i % 1000 == 999 {
                let rss = Self.residentBytes()
                if rss > peak { peak = rss }
            }
        }
        // One more batch to check the trend after the high point.
        for _ in 0..<1000 {
            _ = try session.dispatch(.focus("f.name"))
        }
        let after = Self.residentBytes()
        let growthAfterMid = after > mid ? after - mid : 0
        print("PERF N5 baseline=\(baseline) mid=\(mid) peak=\(peak) after=\(after) growth_after_mid=\(growthAfterMid) bytes")
        // The last half must not grow persistently: allow allocator noise up to 4 MiB.
        XCTAssertLessThan(growthAfterMid, 4 * 1024 * 1024, "N5: memory must not keep growing over 10,000 dispatches")
        // State is still correct after 10,000 dispatches.
        let frame = try session.dispatch(.lifecycle("resume"))
        XCTAssertNotNil(frame.find("f.name"))
        baseline = after
        mid = baseline
    }
}
