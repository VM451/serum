# Gate 0 feasibility

Question: can Blood 0.0.28 build a reusable library with a stable C ABI,
expose opaque state handles, catch traps without killing the process, and be
driven from a native Swift host?

## Decision: Gate 0 remains open

Gate 0 requires the ABI and native input checks on both macOS and Windows.
The Swift ABI spike and current macOS tests establish the rows below.
On Windows, CI now targets Blood's x64 DLL and import library. The Windows
job still needs a native run. The WinUI source also needs an MSBuild project
before its controls can be verified.

The clean macOS checkout passed 20 scoped Swift ABI, field-sync, and
performance tests, 8 Swift conformance tests, and 998 portable C++ checks.
The C++ suite linked the macOS Blood library and passed the 10,000-dispatch
check with Thai, Japanese, and emoji text.

| PRD check | macOS arm64 | Windows x64 |
|---|---|---|
| Native caller invokes Blood exports from fresh sources | Pass. A fresh source snapshot with spaces and Thai characters in its path built the Blood library and ran Swift ABI tests. | Pending native MSVC execution against the DLL. |
| 10,000 dispatches preserve state | Historical Swift spike checked the final count. Current Swift tests exercised more than 10,000 dispatches and verified the session still responded. | The C++ test checks 10,000 serialized dispatches, sequence continuity, and preservation of Unicode text. Pending execution on Windows. |
| Returned buffers are copied and released | The Swift proof cycles returned buffers. The current RSS check grew 49,152 bytes from its midpoint, within the 4 MiB test allowance. | Pending native leak and crash checks. |
| Recovery from a forced trap | Current Swift tests passed trap detection and snapshot restoration. Live recovery remains open. | Pending native host execution. |
| Serial queue and thread registration | Current Swift ABI tests passed serialized dispatch from foreign threads. | Pending native host execution. |
| 200-node frame within N1 | Pass. 221 nodes, 500 measurements, 1.354 ms p95 against 4 ms on an Apple M2. | Pending measurement on the Windows reference machine. |
| Button and text field with Thai IME | Open. Unicode round trips and synthetic composition passed. The native input method has yet to be exercised. | Open. WinUI compilation and Thai IME interaction are pending. |

### Windows build reproduction

The previous Windows job requested `--emit staticlib`. From the clean source
snapshot, Blood 0.0.28 rejected that output for `--target windows-x64`:

```text
error: --staticlib is supported for arm64 Apple and Linux ELF targets only; 'x86_64-pc-windows-msvc' is not supported
```

The same snapshot reached native linking with `--emit cdylib` before the
macOS host failed to start the Windows linker. The native Windows workflow
follows the documented DLL route. Only a Windows ABI failure after the
documented prerequisites are present establishes an upstream issue.
[Blood 0.0.28 target outputs](https://github.com/anomalyco/blood/blob/v0.0.28/docs/targets.md)
[Blood 0.0.28 Windows build guide](https://github.com/anomalyco/blood/blob/v0.0.28/docs/windows-bootstrap.md)

### macOS build and live input evidence

The current tests ran on macOS 27.0.1 with Xcode 27.3 (27C47) selected and
macOS SDK 27.3 available. The clean SwiftPM debug executable records both a
14.0 SDK and a 14.0 minimum in its Mach-O metadata. The freshly packaged debug
app passed strict code-signature verification. The Apple UI metadata check
reported missing `DTXcode` and `DTSDKName`. Native input, on-screen latency,
and Dock reopen still lack live evidence.
[Apple's Xcode 27.3 release](https://developer.apple.com/news/releases/release-20261214h)

## Historical macOS ABI spike (pinned Blood 0.0.28)

Evidence recorded before the main implementation, kept outside the repository
at `/tmp/gate0/` on the build machine:

- The Blood package in `serum_spike/` exports `spike_version`,
  `spike_create`, `spike_dispatch`, `spike_snapshot`, `spike_release`,
  `spike_destroy` plus the runtime symbols `blood_thread_enter`,
  `blood_thread_leave`, `blood_last_trap_code`, `blood_last_trap_msg`.
  Build outputs: `libspike.a` (627,840 bytes), `libspike.dylib` (185,003 bytes)
  and generated header `spike.h`.
- State is stored in a hot-box shared handle (`std.hot.try_box_new_shared`),
  freed on destroy; dispatch returns a libc-allocated frame buffer freed with
  `spike_release`.
- `swifttest.swift` compiled with the system Swift and linked against the
  Blood static library, exercising the C ABI exactly as an adapter would.

Re-run of the compiled host check (`/tmp/gate0/swifttest`) at verification
time:

```
swift frame: count=1;name=hello;event=1
swift trap: code=4
swift worker: state correct
gate0 Swift host: PASS
```

What this proves:

1. Blood 0.0.28 emits a static and dynamic library with a C header.
2. A foreign (Swift) binary calls the exports, manages handles, copies
   returned buffers and frees them through the Blood-exported release
   function.
3. Deterministic traps (a `debug_trap` dispatch) return to the caller with a
   non-zero `blood_last_trap_code` (`4`) and message; the process survives and
   subsequent calls on a new handle work.
4. A serial worker thread performs 10,000 dispatches with correct final state
   (`count=10000` via snapshot), proving foreign-thread enter/leave and
   ownership rules.
5. A Swift/SwiftUI host can link the Blood static library and call it from
   app code (this spike is the basis of `adapters/macos`).

## Platform adapter expansion (authorized ahead of Gate 0)

At the owner's request, experimental host adapters were added for iOS/iPadOS,
Linux, Android (Material 3), and Web (HTML5 + WASM) while desktop Gate 0
remains open:

| Platform | Location | Host checks performed | Open verification |
|---|---|---|---|
| iOS and iPadOS | `adapters/ios/`, `adapters/macos/Sources/SerumMobile/` | Blood `ios-arm64` static library and unsigned `SerumReferenceIOS` target built with Xcode 27.3 (`27C47`), SDK `iphoneos27.3`; processed `Info.plist` passed `apple_ui_gate.py`. | Code signing team, physical-device launch, VoiceOver, Dynamic Type, Thai IME, iPad split-view navigation. |
| Linux (GTK 4) | `adapters/linux/` | Portable C++17 modules and `async_effects.hpp` syntax-checked with Clang on macOS; `antislop scan` clean. | Linux build and runtime with GTK 4, libsoup 3, libsecret, CMake, Wayland/X11, IME, Orca, scroll virtualization. |
| Android (arm64, Material 3) | `adapters/android/` | Material 3 (`material:1.14.0`, `appcompat:1.8.0`, `core:1.20.0`), `Theme.Serum`, `xmllint`, `build-core.sh`, JNI parity, `bridge.cpp` syntax check with stub `jni.h`, 14 WCAG color pairs, and `antislop scan` passed on macOS. | JDK/Gradle/AGP 9.3.2 build, Android SDK 37 / NDK link of `libserum.so` (including 16 KB page alignment), dynamic color, IME, and TalkBack QA on hardware. |
| Web (HTML5 + WASM) | `adapters/web/` | Blood `wasm32-unknown-unknown` cdylib built a 185 KB zero-import `serum.wasm`; `node --test` passed 10/10 tests (all 58 golden frames, 8 scenarios, and live WASM trap recovery); `antislop scan` clean. | Browser layout (desktop/tablet/mobile), real Thai/CJK IME, screen readers, live HTTPS CORS requests, and server-backed or WebCrypto secret storage. |

## Limits of Gate 0 evidence

- The spike ran on macOS. Windows and real Thai input remain required by
  Gate 0. See the current decision above.
