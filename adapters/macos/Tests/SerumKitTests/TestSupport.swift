import XCTest
import Foundation
@testable import SerumKit

func repoRootURL() -> URL {
    // .../adapters/macos/Tests/SerumKitTests/TestSupport.swift -> repo root
    var url = URL(fileURLWithPath: #filePath)
    for _ in 0..<5 { url.deleteLastPathComponent() }
    return url
}

func scenarioDirURL() -> URL { repoRootURL().appendingPathComponent("conformance/scenarios") }
func goldenDirURL() -> URL { repoRootURL().appendingPathComponent("conformance/golden") }

func readJSON(_ url: URL) throws -> [String: Any] {
    let data = try Data(contentsOf: url)
    guard let obj = try JSONSerialization.jsonObject(with: data) as? [String: Any] else {
        throw NSError(domain: "SerumTests", code: 1, userInfo: [NSLocalizedDescriptionKey: "not a JSON object"])
    }
    return obj
}

func isJSONBool(_ any: Any) -> Bool {
    guard let n = any as? NSNumber else { return false }
    return CFGetTypeID(n) == CFBooleanGetTypeID()
}

func propValue(fromJSON any: Any) -> PropValue? {
    if any is NSNull { return nil }
    if let s = any as? String { return .str(s) }
    if let n = any as? NSNumber {
        if isJSONBool(n) { return .bool(n.boolValue) }
        return .u64(n.uint64Value)
    }
    if let arr = any as? [Any] {
        if arr.allSatisfy({ $0 is String }) { return .strList(arr as! [String]) }
        if arr.allSatisfy({ $0 is NSNumber && !isJSONBool($0) }) { return .u64List(arr.map { ($0 as! NSNumber).uint64Value }) }
        return nil
    }
    if let dict = any as? [String: Any] {
        var props = Props()
        for (k, v) in dict {
            guard let pv = propValue(fromJSON: v) else { return nil }
            props[k] = pv
        }
        return .nested(props)
    }
    return nil
}

func props(fromJSON dict: [String: Any]) -> Props? {
    var props = Props()
    for (k, v) in dict {
        guard let pv = propValue(fromJSON: v) else { return nil }
        props[k] = pv
    }
    return props
}

func eventKind(fromName name: String) -> EventKind? {
    switch name {
    case "press": return .press
    case "change": return .change
    case "submit": return .submit
    case "focus": return .focus
    case "select": return .select
    case "range": return .range
    case "dismiss": return .dismiss
    case "action": return .action
    case "back": return .back
    case "lifecycle": return .lifecycle
    case "effect_result": return .effectResult
    default: return nil
    }
}

func event(fromJSON dict: [String: Any]) throws -> Event {
    guard let node = dict["node"] as? String,
          let kindName = dict["kind"] as? String,
          let kind = eventKind(fromName: kindName) else {
        throw NSError(domain: "SerumTests", code: 2, userInfo: [NSLocalizedDescriptionKey: "bad event JSON"])
    }
    var payload = Props()
    if let p = dict["props"] as? [String: Any] {
        guard let converted = props(fromJSON: p) else {
            throw NSError(domain: "SerumTests", code: 3, userInfo: [NSLocalizedDescriptionKey: "bad event props"])
        }
        payload = converted
    }
    return Event(node: node, kind: kind, payload: payload)
}

func hostInfo(fromScenario scenario: [String: Any]) -> HostInfo {
    let h = scenario["host"] as? [String: Any] ?? [:]
    return HostInfo(
        platform: h["platform"] as? String ?? "macos",
        locale: h["locale"] as? String ?? "en-US",
        appearance: h["appearance"] as? String ?? "light"
    )
}

final class ImmediateSuccessHandler: EffectHandler {
    func start(_ effect: Effect, finish: @escaping (EffectOutcome) -> Void) -> EffectTask? {
        finish(.success())
        return nil
    }
}
