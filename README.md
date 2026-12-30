<p align="center">
  <img src="assets/readme/hero.svg" width="100%" alt="Serum: cross-platform native UI framework for Blood targeting macOS, Windows, iOS, iPadOS, Linux, Android, and WebAssembly through a small C ABI and real native controls.">
</p>

# Serum: Native UI Framework for Blood

**Serum** is an open-source, cross-platform native UI framework for the Blood
programming language. You write application state, validation, side-effect
requests, and UI structure once in Blood, emit an immutable versioned UI tree
over a small C ABI, and render it with real platform controls on macOS,
Windows, iOS, iPadOS, Linux, Android, and WebAssembly, with no webview, no
JavaScript runtime, and no custom GPU renderer.

> **v0 status:** macOS builds and passes automated tests (61 Swift tests, 998
> portable C++ checks). `SerumReferenceIOS` cross-builds for `arm64`. Web builds
> a 185 KB zero-import `serum.wasm` and passes 10/10 Node/conformance tests.
> Windows, Linux, and Android Material 3 hosts are source-only pending target
> toolchains. Gate 0 remains open. See [Gate 0](docs/gate0.md) and
> [Verification](docs/verification.md).

## Why Serum stands apart

| | <img src="assets/logos/serum.svg" height="32" alt="Serum logo"><br>**Serum** | <img src="assets/logos/react-native.svg" height="32" alt="React Native logo"><br>**React Native** | <img src="assets/logos/flutter.svg" height="32" alt="Flutter logo"><br>**Flutter** | <img src="assets/logos/rust.svg" height="32" alt="Rust logo"><br>**Rust UI*** | <img src="assets/logos/tauri.svg" height="32" alt="Tauri logo"><br>**Tauri** |
|---|:---:|:---:|:---:|:---:|:---:|
| Real native OS controls | ✅ | ✅ | ❌ | ❌ | ❌ |
| No webview, JS runtime, or custom renderer | ✅ | ❌ | ❌ | ❌ | ❌ |
| State, UI, validation & effects in one language | ✅ Blood | ⚠️ JS/TS | ✅ Dart | ✅ Rust | ❌ Rust + web |
| Immutable, versioned UI tree over a small C ABI | ✅ | ❌ | ❌ | ❌ | ❌ |
| Built-in trap recovery & zero-secret snapshots | ✅ | ❌ | ❌ | ❌ | ❌ |
| Protocol-level windowed lists (> 200 rows) | ✅ | ❌ | ❌ | ❌ | ❌ |
| Golden-frame conformance across hosts | ✅ | ❌ | ❌ | ❌ | ❌ |
| Multi-platform targets (desktop + mobile + web) | 🧪 6 hosts† | ✅ | ✅ | ⚠️ Varies | ✅ |
| Mature production ecosystem | ❌ v0 | ✅ | ✅ | ⚠️ Growing | ✅ |

\* Covers common GPU/webview Rust UI frameworks (such as Dioxus, Slint, and
egui). † macOS tested; iOS/iPadOS arm64 builds unsigned; Web WASM + Node tests
pass (browser QA open); Windows, Linux, and Android await target toolchains.
See [Logo sources](assets/logos/README.md).

## Supported platforms

| Platform | Native adapter | Status |
|---|---|---|
| <img src="assets/logos/macos.svg" width="20" height="20" alt="macOS logo" align="absmiddle"> **macOS** (Apple Silicon) | SwiftUI + AppKit | Builds & 61 Swift tests pass; live UI/IME open |
| <img src="assets/logos/windows.svg" width="20" height="20" alt="Windows logo" align="absmiddle"> **Windows** (x64) | WinUI 3 + C++17 | Portable tests pass on macOS; MSVC/WinUI build open |
| <img src="assets/logos/ios.svg" width="20" height="20" alt="iOS logo" align="absmiddle"> **iOS & iPadOS** (`arm64`) | SwiftUI + UIKit (`SerumMobile`) | Unsigned Xcode 27.3 build passes; signing & device QA open |
| <img src="assets/logos/linux.svg" width="20" height="20" alt="Linux logo" align="absmiddle"> **Linux** (GTK 4) | GTK 4 + libsoup 3 + libsecret | Source & portable C++ syntax checked; Linux build open |
| <img src="assets/logos/android.svg" width="20" height="20" alt="Android logo" align="absmiddle"> **Android** (`arm64-v8a`) | Material 3 (`1.14.0`) + JNI | Source, XML, contrast & `bridge.cpp` checked; SDK/NDK open |
| <img src="assets/logos/web.svg" width="20" height="20" alt="Web logo" align="absmiddle"> **Web** (`wasm32`) | HTML5 + WASM (`185 KB`, 0 imports) | Builds & 10/10 Node/golden tests pass; browser QA open |

Adapters reuse the same Blood reference app and golden frames. iOS/iPadOS,
Linux, Android, and Web were added ahead of Gate 0 closure at the owner's
request. See [Blood 0.0.28 targets](https://github.com/anomalyco/blood/blob/v0.0.28/docs/targets.md).

## Quick start

Requires Apple Silicon, Xcode 27, Python 3, and Blood **0.0.28**
(`~/.blood/bin/blood`, or set `BLOOD`). Blood's macOS floor is macOS 15.

```sh
export PATH="$HOME/.blood/bin:$PATH"   # Blood 0.0.28
./tools/serum build                    # Blood static lib + Swift app + .app bundle
./tools/serum run                      # launch the macOS reference app
```

Create a new app from the reference template:

```sh
./tools/serum new myapp && cd apps/myapp
../../tools/serum build && ../../tools/serum run
```

Platform guides: [iOS/iPadOS](adapters/ios/README.md) ·
[Windows](docs/windows.md) · [Linux](adapters/linux/README.md) ·
[Android](adapters/android/README.md) · [Web](adapters/web/README.md) ·
[All commands](docs/getting-started.md)

## Architecture and key features

- **21 native node kinds** across 8 families with semantic-only tokens and
  required accessible names.
- **Host-owned IME-safe fields** using revisions so native composition is never
  clobbered mid-edit (live Thai IME QA still open).
- **Safe effects:** allowlisted handlers, one terminal result per request,
  timeouts, scope cancellation, and HTTPS-only HTTP.
- **Versioned snapshots** (v1 to v2 migration) and trap recovery with a 2 s
  non-killing watchdog; secrets never enter frames, snapshots, or JSON dumps.
- **Conformance:** 8 scenarios, 58 steps, and 173 checks against golden frames.

## FAQ

**What is Serum?**
Serum is an MIT-licensed cross-platform UI framework for Blood that keeps app
logic and UI structure in Blood while rendering native OS controls through a
versioned C ABI (SwiftUI/AppKit, UIKit, WinUI 3, GTK 4, Material 3, and HTML5).

**How is Serum different from Flutter, React Native, or Tauri?**
Flutter draws its own controls on a GPU canvas, React Native embeds a JS
runtime, and Tauri renders inside a system webview. Serum ships no webview, JS
engine, or custom renderer, and adds protocol-level list windowing, trap
recovery, and secret-redacted snapshots.

**Which platforms work today?**
macOS builds and passes 61 Swift tests and 998 portable C++ checks.
`SerumReferenceIOS` cross-builds unsigned for `arm64`, and the Web adapter
builds a 185 KB zero-import `serum.wasm` passing 10/10 Node/golden tests.
Windows, Linux, and Android Material 3 are source-only pending native toolchains
and device QA.

**Can Serum compile to WebAssembly for the browser?**
Yes. Blood 0.0.28 compiles `serum.reference.abi` to a standalone 185 KB
zero-import `serum.wasm`, paired with the zero-dependency HTML5 host under
`adapters/web/`.

## Docs

[Getting started](docs/getting-started.md) ·
[Architecture](docs/architecture.md) ·
[Protocol & ABI](abi/PROTOCOL.md) ·
[Adapters](docs/adapters.md) ·
[Reference app](docs/reference-app.md) ·
[Verification](docs/verification.md) ·
[Perf](docs/perf.md) ·
[Gate 0](docs/gate0.md) ·
[Gate 1](docs/gate1.md) ·
[Accessibility & IME](docs/accessibility-ime.md) ·
[Security](docs/security.md) ·
[Decisions](docs/decisions.md) ·
[llms.txt](llms.txt) ·
[llms-full.txt](llms-full.txt) ·
[AGENTS.md](AGENTS.md) ·
[Contributing](CONTRIBUTING.md)

## License

MIT. See [LICENSE](LICENSE).
