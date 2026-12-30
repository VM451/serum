# AGENTS.md

Instructions for AI coding agents working in `VM451/serum`.

## Project summary

Serum is an MIT-licensed cross-platform native UI framework for **Blood 0.0.28**.
Application state, validation, side-effect requests, and pure `view(state)` live
in Blood. Thin native hosts render real platform controls over a versioned
binary protocol (v1) and small C ABI (`serum_*`).

## Repository map

- `core/`: Blood core protocol, component builders, validators, list windowing
- `abi/`: `PROTOCOL.md`, engine, and `serum.reference.abi` C ABI exports
- `examples/reference/`: Shared Blood reference app (Form, Rows, Network, Lab)
- `conformance/`: 8 scenarios and 58 golden binary frames (173 checks)
- `adapters/macos/`: SwiftPM package (`SerumKit`, `SerumMobile`, `SerumReference`, `SerumInspect`)
- `adapters/ios/`: `SerumReferenceIOS` Xcode project (`generic/platform=iOS`, arm64)
- `adapters/windows/`: Portable C++17 adapter (DLL/CMake) and WinUI 3 source
- `adapters/linux/`: GTK 4, libsoup 3, and libsecret C++17 host source
- `adapters/android/`: Material 3 (`1.14.0`), AppCompat, Core, and JNI bridge source
- `adapters/web/`: Zero-dependency HTML5 + ES modules + Blood WASM host
- `docs/`: Architecture, Gate 0, verification, perf, security, IME, Windows guide
- `tools/serum`: Local build, run, test, inspect, conformance, and scaffold CLI
- `llms.txt`, `llms-full.txt`: Machine-readable summaries for search and AI assistants

## Common commands

```sh
./tools/serum build                                 # Blood staticlib + macOS Swift app
swift test --package-path adapters/macos            # 61 Swift tests + N1/N4/N5 perf
./adapters/web/build-core.sh                        # 185 KB zero-import serum.wasm
node --test adapters/web/tests/conformance.test.mjs # 10/10 Node + 58 golden + live WASM tests
```

## Working rules

- Keep protocol constants, 21 node kinds, 12 event kinds, snapshot schema v2,
  and secret redaction aligned across `abi/PROTOCOL.md`, `core/`, and all hosts.
- Never leak `secureField` text or `secret.*` `value` props into frames,
  snapshots, logs, JSON dumps, or plaintext browser storage.
- Never claim unbuilt or unrun platforms passed. Windows (MSVC/WinUI), Linux
  (GTK 4), Android (SDK/NDK/Gradle), live browser QA, and physical iOS/macOS
  UI/IME checks remain distinct from host-side static or unit checks.
- Keep hand-authored source files concise (target under 500 lines, never 1,000+).
- Do not commit `.agents/`, build artifacts (`build/`, `dist/`), or secrets.
- Run `xcodebuild -project adapters/ios/SerumReference.xcodeproj -scheme SerumReferenceIOS`
  for iOS so it does not collide with the SwiftPM `SerumReference` macOS scheme.
