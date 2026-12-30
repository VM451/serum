import Foundation
import CSerum

/// Owns one Blood app instance. Every call runs on this session's serial core
/// queue wrapped in `blood_thread_enter` / `blood_thread_leave`, and the Blood
/// trap code is checked after every exported call (zero is not proof of
/// success). Returned buffers are copied before `serum_release`.
public final class CoreSession: @unchecked Sendable {
    public let manifest: AppManifest
    public let host: HostInfo
    private let queue: DispatchQueue
    private let queueKey = DispatchSpecificKey<UInt8>()
    private var handle: UInt64 = 0
    private var closed = false

    /// Fetch the app manifest through the C ABI (handshake data).
    public static func fetchManifest() throws -> AppManifest {
        let rc = blood_thread_enter()
        guard rc == 0 else { throw CoreError.threadRejected(rc) }
        defer { blood_thread_leave() }
        var outLen: UInt64 = 0
        let ptr = serum_app_manifest(&outLen)
        try checkTrap("serum_app_manifest")
        guard let p = ptr else { throw CoreError.invalidManifest("serum_app_manifest returned NULL") }
        let bytes = takeBuffer(p, outLen)
        let props: Props
        do {
            props = try BinaryCodec.decodeProps(bytes)
        } catch {
            throw CoreError.invalidManifest("manifest bytes are invalid: \(error)")
        }
        guard let name = props.str("name") else { throw CoreError.invalidManifest("missing name") }
        guard let proto = props.u64("protocol") else { throw CoreError.invalidManifest("missing protocol") }
        guard let snap = props.u64("snapshot_version") else { throw CoreError.invalidManifest("missing snapshot_version") }
        guard snap >= 1, snap <= UInt64(UInt16.max) else { throw CoreError.invalidManifest("bad snapshot_version") }
        return AppManifest(
            name: name,
            protocolVersion: proto,
            snapshotVersion: snap,
            customViews: props.strs("custom_views") ?? [],
            customEffects: props.strs("custom_effects") ?? [],
            builtinEffects: props.strs("builtin_effects") ?? []
        )
    }

    private static func checkTrap(_ during: String) throws {
        let code = blood_last_trap_code()
        if code != 0 {
            let msg: String
            if let cstr = blood_last_trap_msg() {
                msg = String(cString: cstr)
            } else {
                msg = "no trap message"
            }
            throw CoreError.trap(code: code, message: msg, during: during)
        }
    }

    /// Copies a returned buffer and frees it through the ABI. Caller must have
    /// checked the trap code already (a trapped call returns NULL).
    private static func takeBuffer(_ ptr: UnsafeMutablePointer<UInt8>, _ len: UInt64) -> [UInt8] {
        defer { serum_release(ptr) }
        if len == 0 { return [] }
        return Array(UnsafeBufferPointer(start: ptr, count: Int(len)))
    }

    /// Create an instance. Performs the protocol handshake and the startup
    /// custom view/effect registration check. An invalid saved snapshot is not
    /// an error: the core starts clean.
    public init(
        host: HostInfo,
        savedSnapshot: [UInt8]? = nil,
        registeredViews: Set<String>? = nil,
        registeredEffects: Set<String>? = nil
    ) throws {
        let q = DispatchQueue(label: "serum.core.serial")
        self.queue = q
        self.host = host
        q.setSpecific(key: queueKey, value: 1)

        let manifest = try CoreSession.fetchManifest()
        guard manifest.protocolVersion == UInt64(ProtocolConst.version) else {
            throw CoreError.protocolMismatch(expected: ProtocolConst.version, got: UInt32(truncatingIfNeeded: manifest.protocolVersion))
        }
        if let views = registeredViews {
            for v in manifest.customViews where !views.contains(v) {
                throw CoreError.missingCustomView(v)
            }
        }
        if let effects = registeredEffects {
            for e in manifest.customEffects where !effects.contains(e) {
                throw CoreError.missingCustomEffect(e)
            }
        }
        self.manifest = manifest

        let hostBytes = BinaryCodec.encodeHostInfo(host)
        let saved = savedSnapshot ?? []
        let created: UInt64 = try q.sync {
            let rc = blood_thread_enter()
            guard rc == 0 else { throw CoreError.threadRejected(rc) }
            defer { blood_thread_leave() }
            let reported = serum_protocol_version()
            try CoreSession.checkTrap("serum_protocol_version")
            guard reported == ProtocolConst.version else {
                throw CoreError.protocolMismatch(expected: ProtocolConst.version, got: reported)
            }
            let h = hostBytes.withUnsafeBufferPointer { hb in
                saved.withUnsafeBufferPointer { sb in
                    serum_create(hb.baseAddress, hb.count, sb.baseAddress, sb.count)
                }
            }
            try CoreSession.checkTrap("serum_create")
            guard h != 0 else { throw CoreError.createFailed }
            return h
        }
        self.handle = created
    }

    deinit {
        if !closed, handle != 0 {
            // Best effort on deinit: destroy through the serial queue.
            let h = handle
            queue.sync {
                let rc = blood_thread_enter()
                if rc == 0 {
                    serum_destroy(h)
                    _ = blood_last_trap_code()
                    blood_thread_leave()
                }
            }
        }
    }

    public var isOpen: Bool {
        queue.sync { !closed && handle != 0 }
    }

    private func onCore<T>(_ during: String, _ body: () throws -> T) throws -> T {
        try queue.sync {
            guard !closed, handle != 0 else { throw CoreError.closed }
            let rc = blood_thread_enter()
            guard rc == 0 else { throw CoreError.threadRejected(rc) }
            defer { blood_thread_leave() }
            let value = try body()
            try CoreSession.checkTrap(during)
            return value
        }
    }

    private func dispatchOnQueue(_ event: Event) throws -> Frame {
        let bytes = BinaryCodec.encodeEvent(event)
        var outLen: UInt64 = 0
        let h = handle
        let ptr = bytes.withUnsafeBufferPointer { buf in
            serum_dispatch(h, buf.baseAddress, buf.count, &outLen)
        }
        try CoreSession.checkTrap("serum_dispatch")
        guard let p = ptr else { throw CoreError.invalidEvent }
        let frameBytes = CoreSession.takeBuffer(p, outLen)
        do {
            return try BinaryCodec.decodeFrame(frameBytes)
        } catch let err as DecodeError {
            throw CoreError.badFrame(err)
        }
    }

    /// Synchronous dispatch on the serial core queue.
    public func dispatch(_ event: Event) throws -> Frame {
        try onCore("serum_dispatch") { try dispatchOnQueue(event) }
    }

    public func snapshot() throws -> [UInt8] {
        try onCore("serum_snapshot") {
            var outLen: UInt64 = 0
            let ptr = serum_snapshot(handle, &outLen)
            try CoreSession.checkTrap("serum_snapshot")
            guard let p = ptr else { throw CoreError.snapshotFailed }
            return CoreSession.takeBuffer(p, outLen)
        }
    }

    public func inspect() throws -> String {
        try onCore("serum_inspect") {
            var outLen: UInt64 = 0
            let ptr = serum_inspect(handle, &outLen)
            try CoreSession.checkTrap("serum_inspect")
            guard let p = ptr else { throw CoreError.inspectFailed }
            let bytes = CoreSession.takeBuffer(p, outLen)
            return String(decoding: bytes, as: UTF8.self)
        }
    }

    public func destroy() {
        let work: () -> Void = {
            guard !self.closed, self.handle != 0 else { return }
            let rc = blood_thread_enter()
            if rc == 0 {
                serum_destroy(self.handle)
                let code = blood_last_trap_code()
                if code != 0 {
                    let msg = blood_last_trap_msg().map { String(cString: $0) } ?? ""
                    NSLog("Serum: serum_destroy trap code %d: %@", code, msg)
                }
                blood_thread_leave()
            }
            self.handle = 0
            self.closed = true
        }
        if DispatchQueue.getSpecific(key: queueKey) != nil {
            work()
        } else {
            queue.sync(execute: work)
        }
    }

    // MARK: - Async wrappers (callers stay off the core queue)

    public func dispatchAsync(_ event: Event) async throws -> Frame {
        try await withCheckedThrowingContinuation { (cont: CheckedContinuation<Frame, Error>) in
            queue.async {
                do {
                    cont.resume(returning: try self.dispatchOnQueue(event))
                } catch {
                    cont.resume(throwing: error)
                }
            }
        }
    }

    public func snapshotAsync() async throws -> [UInt8] {
        try await withCheckedThrowingContinuation { (cont: CheckedContinuation<[UInt8], Error>) in
            queue.async {
                do {
                    guard !self.closed, self.handle != 0 else { throw CoreError.closed }
                    let rc = blood_thread_enter()
                    guard rc == 0 else { throw CoreError.threadRejected(rc) }
                    defer { blood_thread_leave() }
                    var outLen: UInt64 = 0
                    let ptr = serum_snapshot(self.handle, &outLen)
                    try CoreSession.checkTrap("serum_snapshot")
                    guard let p = ptr else { throw CoreError.snapshotFailed }
                    cont.resume(returning: CoreSession.takeBuffer(p, outLen))
                } catch {
                    cont.resume(throwing: error)
                }
            }
        }
    }

    public func inspectAsync() async throws -> String {
        try await withCheckedThrowingContinuation { (cont: CheckedContinuation<String, Error>) in
            queue.async {
                do {
                    guard !self.closed, self.handle != 0 else { throw CoreError.closed }
                    let rc = blood_thread_enter()
                    guard rc == 0 else { throw CoreError.threadRejected(rc) }
                    defer { blood_thread_leave() }
                    var outLen: UInt64 = 0
                    let ptr = serum_inspect(self.handle, &outLen)
                    try CoreSession.checkTrap("serum_inspect")
                    guard let p = ptr else { throw CoreError.inspectFailed }
                    let bytes = CoreSession.takeBuffer(p, outLen)
                    cont.resume(returning: String(decoding: bytes, as: UTF8.self))
                } catch {
                    cont.resume(throwing: error)
                }
            }
        }
    }

    /// Destroy asynchronously (serialized behind pending work).
    public func destroyAsync() async {
        await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
            queue.async {
                if !self.closed, self.handle != 0 {
                    let rc = blood_thread_enter()
                    if rc == 0 {
                        serum_destroy(self.handle)
                        _ = blood_last_trap_code()
                        blood_thread_leave()
                    }
                    self.handle = 0
                    self.closed = true
                }
                cont.resume()
            }
        }
    }
}
