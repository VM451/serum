import Foundation

public struct EffectOutcome: Equatable, Sendable {
    public enum Status: String, Sendable {
        case success, failure, cancelled, timeout
    }

    public var status: Status
    public var result: Props

    public init(status: Status, result: Props = Props()) {
        self.status = status
        self.result = result
    }

    public static func success(_ result: Props = Props()) -> EffectOutcome {
        EffectOutcome(status: .success, result: result)
    }

    public static func failure(_ message: String) -> EffectOutcome {
        EffectOutcome(status: .failure, result: Props(["message": .str(message)]))
    }
}

/// Cancellation handle returned by an effect handler.
public protocol EffectTask: AnyObject {
    func cancel()
}

/// Executes one effect and calls `finish` with its terminal result. The
/// executor enforces exactly-once delivery, timeout and scope cancellation.
public protocol EffectHandler: AnyObject {
    func start(_ effect: Effect, finish: @escaping (EffectOutcome) -> Void) -> EffectTask?
}

public enum EffectRegistryError: Error, CustomStringConvertible {
    case duplicate(String)
    case unknown(String)

    public var description: String {
        switch self {
        case .duplicate(let kind): return "Effect handler '\(kind)' is already registered."
        case .unknown(let kind): return "No effect handler is registered for '\(kind)'."
        }
    }
}

/// Host allowlist of effect types. Only registered kinds can run; each app
/// registers the built-ins it supports plus its custom effects.
public final class EffectRegistry {
    private let lock = NSLock()
    private var handlers: [String: EffectHandler] = [:]

    public init() {}

    public func register(_ kind: String, _ handler: EffectHandler) throws {
        lock.lock()
        defer { lock.unlock() }
        if handlers[kind] != nil { throw EffectRegistryError.duplicate(kind) }
        handlers[kind] = handler
    }

    public func handler(for kind: String) -> EffectHandler? {
        lock.lock()
        defer { lock.unlock() }
        return handlers[kind]
    }

    public var kinds: Set<String> {
        lock.lock()
        defer { lock.unlock() }
        return Set(handlers.keys)
    }

    public func contains(_ kind: String) -> Bool {
        handler(for: kind) != nil
    }
}

/// Runs effects from frames. Guarantees:
/// - exactly one terminal outcome per submitted effect (success, failure,
///   cancelled or timeout), even if a handler reports twice or reports late;
/// - per-effect timeout from `effect.timeoutMs`;
/// - effects scoped to a screen are cancelled when that screen is destroyed;
/// - unknown effect kinds are an error: logged and reported as a failure result;
/// - the host never retries; app code decides retries.
public final class EffectExecutor {
    private struct Slot {
        let effect: Effect
        var finished: Bool
        var task: EffectTask?
        var timeout: DispatchWorkItem?
    }

    private let lock = NSLock()
    private var slots: [UInt64: Slot] = [:]
    private var completedIds: Set<UInt64> = []
    private let registry: EffectRegistry
    private let emitResult: (Event) -> Void
    private let emitDiagnostic: (String) -> Void
    private let timerQueue: DispatchQueue

    public init(
        registry: EffectRegistry,
        emitResult: @escaping (Event) -> Void,
        emitDiagnostic: @escaping (String) -> Void
    ) {
        self.registry = registry
        self.emitResult = emitResult
        self.emitDiagnostic = emitDiagnostic
        self.timerQueue = DispatchQueue(label: "serum.effects.timers", attributes: .concurrent)
    }

    public func submit(_ effect: Effect) {
        lock.lock()
        if slots[effect.requestId] != nil || completedIds.contains(effect.requestId) {
            lock.unlock()
            emitDiagnostic("Duplicate effect request_id \(effect.requestId) ignored for '\(effect.kind)'.")
            return
        }
        guard let handler = registry.handler(for: effect.kind) else {
            lock.unlock()
            emitDiagnostic("Unsupported effect '\(effect.kind)' is not in the host allowlist for platform macos.")
            emitResult(Event.effectResult(
                requestId: effect.requestId,
                status: EffectOutcome.Status.failure.rawValue,
                result: Props(["message": .str("Unsupported effect '\(effect.kind)' on macos.")])
            ))
            return
        }
        slots[effect.requestId] = Slot(effect: effect, finished: false, task: nil, timeout: nil)
        lock.unlock()

        let work = DispatchWorkItem { [weak self] in
            self?.finish(effect.requestId, EffectOutcome(status: .timeout))
        }
        lock.lock()
        slots[effect.requestId]?.timeout = work
        lock.unlock()
        timerQueue.asyncAfter(deadline: .now() + .milliseconds(Int(effect.timeoutMs)), execute: work)

        let task = handler.start(effect) { [weak self] outcome in
            self?.finish(effect.requestId, outcome)
        }

        var cancelNow = false
        lock.lock()
        if var slot = slots[effect.requestId], !slot.finished {
            slot.task = task
            slots[effect.requestId] = slot
        } else {
            // The handler finished synchronously while starting.
            cancelNow = true
        }
        lock.unlock()
        if cancelNow {
            task?.cancel()
        }
    }

    private func finish(_ requestId: UInt64, _ outcome: EffectOutcome) {
        lock.lock()
        guard var slot = slots[requestId], !slot.finished else {
            lock.unlock()
            return
        }
        slot.finished = true
        let effect = slot.effect
        let task = slot.task
        let timeout = slot.timeout
        slots.removeValue(forKey: requestId)
        completedIds.insert(requestId)
        lock.unlock()

        timeout?.cancel()
        // Marking finished happened under the lock before cancelling, so any
        // outcome the handler reports from its cancel path is ignored.
        task?.cancel()
        emitResult(Event.effectResult(
            requestId: effect.requestId,
            status: outcome.status.rawValue,
            result: outcome.result
        ))
    }

    /// Cancel all active effects whose scope is in the given set. Used when a
    /// frame no longer contains the screen that owns a scope.
    public func cancelScopes(notAlive aliveScopes: Set<String>) {
        let ids: [UInt64]
        lock.lock()
        ids = slots.values.filter { !aliveScopes.contains($0.effect.scope) }.map { $0.effect.requestId }
        lock.unlock()
        for id in ids {
            finish(id, EffectOutcome(status: .cancelled))
        }
    }

    public func cancelAll() {
        let ids: [UInt64]
        lock.lock()
        ids = slots.values.map { $0.effect.requestId }
        lock.unlock()
        for id in ids {
            finish(id, EffectOutcome(status: .cancelled))
        }
    }

    public var activeCount: Int {
        lock.lock()
        defer { lock.unlock() }
        return slots.count
    }

    public func isActive(_ requestId: UInt64) -> Bool {
        lock.lock()
        defer { lock.unlock() }
        return slots[requestId] != nil
    }
}
