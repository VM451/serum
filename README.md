<p align="center">
  <img src="assets/readme/hero.svg" width="100%" alt="Serum: native UI framework for Blood. Write app state and UI once in Blood, then render through a small C ABI with SwiftUI and AppKit on macOS and WinUI 3 on Windows. The Windows host is source only and has not been compiled or run yet.">
</p>

**Serum** is a native UI framework for Blood. App state and UI logic are written
once in Blood. The core emits an immutable, versioned UI tree over a small C
ABI. Thin hosts render that tree with native controls: SwiftUI and AppKit on
macOS, and WinUI 3 on Windows.

> **v0 status:** The macOS host builds and its automated tests pass. The
> Windows WinUI 3 host awaits its first native build. Gate 0 remains open for
> Windows ABI execution and live Thai input on both platforms. See [Gate 0](docs/gate0.md).

## Quick start

Use an Apple Silicon Mac with Xcode 27, Python 3, and Blood **0.0.28**
(`~/.blood/bin/blood`, or set `BLOOD`). Blood's macOS deployment floor is
macOS 15, and current native validation targets macOS 27.
[Windows setup](docs/windows.md)

```sh
export PATH="$HOME/.blood/bin:$PATH"   # Blood 0.0.28
./tools/serum build                    # Blood static library + Swift app + .app bundle
./tools/serum run                      # run the macOS reference app
```

Create a new app from the reference template:

```sh
./tools/serum new myapp
cd apps/myapp
../../tools/serum build
../../tools/serum run
```

The app starts on the **Form** screen. Use the sidebar for **Rows** (a
10,000-row windowed list), **Network**, and **Lab**, and use `Cmd+,` or the
Debug menu for the tree inspector and a simulated core trap. All commands are
listed in `docs/getting-started.md`.

## Status

| Area | State |
|---|---|
| Blood core, ABI exports, reference app logic, conformance generator | Implemented and tested with pinned Blood 0.0.28. |
| macOS host (SwiftUI + AppKit controls, SwiftPM package) | Builds and all Swift tests pass. Release `.app` bundle is produced and ad-hoc signed. On-screen visual, VoiceOver, and IME passes were **not** run. |
| Portable C++17 adapter (Windows protocol layer) | 998 checks passed on macOS with Clang and the Blood static library. MSVC execution is pending. |
| WinUI 3 host (`adapters/windows/winui/`) | Source written; **not compiled or run** on Windows. |
| Gate 0 (toolchain and native input) | macOS ABI evidence recorded. Windows DLL execution and live Thai IME on both platforms are open. |
| Gate 1 (3-way comparison with SwiftUI / SwiftCrossUI) | Plain SwiftUI baseline measured; **SwiftCrossUI comparison was not run** (see `docs/gate1.md`). |
| Performance budgets N1–N6 | N1, N4, N5 measured host-side; N2, N3 (on-screen), N6 (Windows) not measured. See `docs/perf.md`. |

**Open verification:** on-screen layout, VoiceOver/Narrator, keyboard-only
navigation, and real IME input were not checked by hand. Windows builds,
Windows accessibility, Windows performance, and N6 size sign-off are still
open. `docs/verification.md` lists every check and gap.

## Platform coverage

| Platform | Adapter and status |
|---|---|
| macOS (Apple Silicon) | SwiftUI and AppKit adapter implemented. Automated tests pass; live verification remains open. |
| Windows (x64) | WinUI 3 source with a separate MSVC DLL test job ready for its first run. |
| iOS and iPadOS | `SerumMobile` SwiftUI/UIKit host and `SerumReferenceIOS` Xcode project implemented (`adapters/ios/`). Unsigned `arm64` cross-build passes with Xcode 27.3 and SDK `iphoneos27.3`; physical-device signing and QA remain open. |
| Linux (x64 and arm64) | GTK 4 C++ host with libsoup 3 and libsecret implemented (`adapters/linux/`). Portable C++17 syntax checked on macOS; Linux build and runtime QA remain open. |
| Android (arm64) | Framework-view Java host and JNI C++ bridge implemented (`adapters/android/`). `bridge.cpp` syntax-checked on macOS with a stub `jni.h`; SDK/NDK/Gradle build and device QA remain open. |
| Web | Planned HTML control adapter with a WASM bridge. Browser input, accessibility and effect parity need a separate gate. |
| Additional targets | Mac Catalyst, tvOS, visionOS, watchOS, Intel Macs and Windows on Arm need individual feasibility checks and supported control mapping. |

The platform checks reuse the same Blood reference app and golden frames.
The iOS/iPadOS, Linux, and Android adapters were added ahead of Gate 0 closure
at the owner's request; Gate 0 itself remains open.
[Blood 0.0.28 compiler targets](https://github.com/anomalyco/blood/blob/v0.0.28/docs/targets.md)

## What you get

- **One core in Blood:** state, update, pure view, prop validation, snapshots,
  effects, and list windowing live in one language.
- **21 native node kinds** across 8 component families, with semantic-only
  tokens and required accessible names.
- **Windowed lists** above 200 rows: the 10,000-row sample only receives its
  visible window plus overscan.
- **Versioned snapshots** with v1 → v2 migration; secret values never enter
  frames, JSON dumps, or snapshots.
- **Safe effects:** allowlisted handlers, exactly one terminal result per
  request, per-request timeouts, scope cancellation, and HTTPS-only HTTP.
- **Recovery and inspection:** trap recovery with a retry policy, a 2 s
  watchdog that reports without killing the core thread, and a debug tree
  inspector.
- **Conformance:** 8 scenarios, 58 steps, and 173 checks compare both hosts
  against golden frames generated by the real Blood core.

## How Serum compares

| | <img src="assets/logos/serum.svg" height="32" alt="Serum logo"><br>**Serum** | <img src="assets/logos/react-native.svg" height="32" alt="React Native logo"><br>**React Native** | <img src="assets/logos/flutter.svg" height="32" alt="Flutter logo"><br>**Flutter** | <img src="assets/logos/rust.svg" height="32" alt="Rust logo"><br>**Rust UI*** | <img src="assets/logos/tauri.svg" height="32" alt="Tauri logo"><br>**Tauri** |
|---|:---:|:---:|:---:|:---:|:---:|
| macOS and Windows from one codebase | Windows pending | ✅ | ✅ | ✅ | ✅ |
| Native OS controls | ✅ | ✅ | ❌ | ❌ | ❌ |
| No webview or custom UI renderer | ✅ | ✅ | ❌ | ❌ | ❌ |
| App state and UI logic in one language | ✅ Blood | ✅ JS/TS | ✅ Dart | ✅ Rust | ❌ Rust + web UI |
| Windows support available today | ❌ | ✅ | ✅ | ✅ | ✅ |
| Mature production ecosystem | ❌ | ✅ | ✅ | ❌ | ✅ |

\* Rust UI covers desktop frameworks such as Dioxus, Slint and egui; the marks
show the common case. Tauri renders in the system webview. Serum is v0: the
macOS host is tested, while the Windows WinUI 3 host is written but **not
compiled or run** (see `docs/windows.md`).

Third-party names and logos are trademarks of their respective owners and are
used here for identification only. Logo sources are listed in
`assets/logos/README.md`.

## Documentation

- `docs/getting-started.md` — clean machine to running app
- `docs/architecture.md` — layers, data flow, invariants
- `abi/PROTOCOL.md` — C ABI, wire formats, snapshots, errors, conformance format
- `docs/adapters.md` — writing a host: components, effects, custom views, recovery
- `docs/reference-app.md` — what the reference app demonstrates and how it is tested
- `docs/verification.md` — every check that ran, with results, and what did not run
- `docs/perf.md` — budgets N1–N6 and measurements (reference machines recorded first)
- `docs/gate0.md`, `docs/gate1.md` — gate evidence
- `docs/accessibility-ime.md` — accessibility and IME checklist (manual parts open)
- `docs/security.md` — security and privacy properties and threat model
- `docs/decisions.md` — engineering decisions (Q1–Q7), name check, limitations
- `docs/windows.md` — Windows adapter and WinUI build status
- `CONTRIBUTING.md` — workflow and rules

## License

MIT. See `LICENSE`.
