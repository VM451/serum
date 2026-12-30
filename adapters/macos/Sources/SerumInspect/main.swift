import Foundation
import SerumKit

// Debug tree inspector CLI: prints the core JSON dump for a screen.
// Usage: SerumInspect [screen]   (screen: form, rows, network, lab)
let args = CommandLine.arguments
let screen = args.count > 1 ? args[1] : "form"
let host = HostInfo(platform: "macos", locale: Locale.current.identifier, appearance: "light")
do {
    let session = try CoreSession(
        host: host,
        savedSnapshot: nil,
        registeredViews: ["reference.status"],
        registeredEffects: ["reference.attention"]
    )
    defer { session.destroy() }
    _ = try session.dispatch(.lifecycle("start"))
    if ["form", "rows", "network", "lab"].contains(screen) && screen != "form" {
        _ = try session.dispatch(.select("nav", key: screen))
    } else if !["form", "rows", "network", "lab"].contains(screen) {
        FileHandle.standardError.write(Data("serum inspect: unknown screen '\(screen)' (use form, rows, network or lab)\n".utf8))
        exit(2)
    }
    print(try session.inspect())
} catch {
    FileHandle.standardError.write(Data("serum inspect: \(error)\n".utf8))
    exit(1)
}
