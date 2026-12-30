import Foundation
import AppKit
import Security
import SerumKit

/// HTTPS-only network handler (URLSession). TLS runs in the platform stack.
final class URLSessionHTTPSHandler: EffectHandler {
    private let session: URLSession

    init() {
        let config = URLSessionConfiguration.ephemeral
        config.timeoutIntervalForRequest = 15
        config.requestCachePolicy = .reloadIgnoringLocalCacheData
        session = URLSession(configuration: config)
    }

    func start(_ effect: Effect, finish: @escaping (EffectOutcome) -> Void) -> EffectTask? {
        guard let raw = effect.payload.str("url"),
              let url = URL(string: raw),
              url.scheme?.lowercased() == "https" else {
            finish(.failure("Only HTTPS URLs are allowed."))
            return nil
        }
        var request = URLRequest(url: url)
        request.httpMethod = effect.payload.str("method") ?? "GET"
        if let body = effect.payload.str("body") {
            request.httpBody = Data(body.utf8)
        }
        let task = session.dataTask(with: request) { data, response, error in
            if let error = error as NSError? {
                if error.domain == NSURLErrorDomain && error.code == NSURLErrorCancelled {
                    finish(EffectOutcome(status: .cancelled))
                } else if error.domain == NSURLErrorDomain && error.code == NSURLErrorTimedOut {
                    finish(EffectOutcome(status: .timeout))
                } else {
                    finish(.failure(error.localizedDescription))
                }
                return
            }
            let status = (response as? HTTPURLResponse)?.statusCode ?? 0
            let bytes = data?.count ?? 0
            if status >= 200 && status < 300 {
                finish(.success(Props([
                    "status": .u64(UInt64(status)),
                    "bytes": .u64(UInt64(bytes)),
                ])))
            } else {
                finish(.failure("HTTP status \(status)"))
            }
        }
        task.resume()
        return URLSessionTaskBox(task: task)
    }
}

final class URLSessionTaskBox: EffectTask {
    private let task: URLSessionDataTask
    init(task: URLSessionDataTask) { self.task = task }
    func cancel() { task.cancel() }
}

/// Local key-value storage handler (UserDefaults).
final class UserDefaultsStorageHandler: EffectHandler {
    private let defaults: UserDefaults
    private let prefix: String

    init(defaults: UserDefaults = .standard, prefix: String = "serum.") {
        self.defaults = defaults
        self.prefix = prefix
    }

    func start(_ effect: Effect, finish: @escaping (EffectOutcome) -> Void) -> EffectTask? {
        guard let key = effect.payload.str("key"), !key.isEmpty else {
            finish(.failure("Storage key is missing."))
            return nil
        }
        let full = prefix + key
        switch effect.kind {
        case ProtocolConst.effectStorageGet:
            if let value = defaults.string(forKey: full) {
                finish(.success(Props(["value": .str(value)])))
            } else {
                finish(.failure("No value for key '\(key)'."))
            }
        case ProtocolConst.effectStorageSet:
            defaults.set(effect.payload.str("value") ?? "", forKey: full)
            finish(.success())
        case ProtocolConst.effectStorageRemove:
            defaults.removeObject(forKey: full)
            finish(.success())
        default:
            finish(.failure("Unsupported storage effect '\(effect.kind)'."))
        }
        return nil
    }
}

/// Secret handler using the macOS Keychain (generic password items).
final class KeychainSecretHandler: EffectHandler {
    private let service: String

    init(service: String = "com.serum.reference") {
        self.service = service
    }

    private func baseQuery(_ account: String) -> [String: Any] {
        [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account,
        ]
    }

    func start(_ effect: Effect, finish: @escaping (EffectOutcome) -> Void) -> EffectTask? {
        guard let key = effect.payload.str("key"), !key.isEmpty else {
            finish(.failure("Secret key is missing."))
            return nil
        }
        switch effect.kind {
        case ProtocolConst.effectSecretGet:
            var query = baseQuery(key)
            query[kSecReturnData as String] = true
            query[kSecMatchLimit as String] = kSecMatchLimitOne
            var item: CFTypeRef?
            let status = SecItemCopyMatching(query as CFDictionary, &item)
            if status == errSecSuccess, let data = item as? Data, let value = String(data: data, encoding: .utf8) {
                finish(.success(Props(["value": .str(value)])))
            } else if status == errSecItemNotFound {
                finish(.failure("No secret for key '\(key)'."))
            } else {
                finish(.failure("Keychain read failed (status \(status))."))
            }
        case ProtocolConst.effectSecretSet:
            let data = Data((effect.payload.str("value") ?? "").utf8)
            let query = baseQuery(key)
            let existing = SecItemCopyMatching(query as CFDictionary, nil)
            let status: OSStatus
            if existing == errSecSuccess {
                status = SecItemUpdate(query as CFDictionary, [kSecValueData as String: data] as CFDictionary)
            } else {
                var add = query
                add[kSecValueData as String] = data
                add[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
                status = SecItemAdd(add as CFDictionary, nil)
            }
            finish(status == errSecSuccess ? .success() : .failure("Keychain write failed (status \(status))."))
        case ProtocolConst.effectSecretDelete:
            let status = SecItemDelete(baseQuery(key) as CFDictionary)
            finish(status == errSecSuccess || status == errSecItemNotFound ? .success() : .failure("Keychain delete failed (status \(status))."))
        default:
            finish(.failure("Unsupported secret effect '\(effect.kind)'."))
        }
        return nil
    }
}

/// Custom effect "reference.attention": bounce the Dock icon and play a sound.
final class AttentionHandler: EffectHandler {
    func start(_ effect: Effect, finish: @escaping (EffectOutcome) -> Void) -> EffectTask? {
        DispatchQueue.main.async {
            NSApp.requestUserAttention(.informationalRequest)
            NSSound(named: "Glass")?.play()
            finish(.success())
        }
        return nil
    }
}

/// Host allowlist for the reference app: all built-ins plus the custom effect.
func makePlatformRegistry() throws -> EffectRegistry {
    let registry = EffectRegistry()
    try registry.register(ProtocolConst.effectHTTPRequest, URLSessionHTTPSHandler())
    let storage = UserDefaultsStorageHandler()
    try registry.register(ProtocolConst.effectStorageGet, storage)
    try registry.register(ProtocolConst.effectStorageSet, storage)
    try registry.register(ProtocolConst.effectStorageRemove, storage)
    let secrets = KeychainSecretHandler()
    try registry.register(ProtocolConst.effectSecretGet, secrets)
    try registry.register(ProtocolConst.effectSecretSet, secrets)
    try registry.register(ProtocolConst.effectSecretDelete, secrets)
    try registry.register("reference.attention", AttentionHandler())
    return registry
}
