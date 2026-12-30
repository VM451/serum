# Windows adapter status and guide

## Status

| Item | Status |
|---|---|
| Portable C++17 adapter (`adapters/windows/include`, `src/`) | Built and tested on macOS with Clang against the Blood static library. |
| MSVC build of the portable adapter | The CI job is configured to link and exercise the Blood DLL. A native Windows run is pending. |
| CMake build (`adapters/windows/CMakeLists.txt`) | Windows configuration targets the generated C header, import library, and DLL. |
| WinUI 3 host (`adapters/windows/winui/`) | Source written; **not compiled or run**. XAML code-behind headers (`*.xaml.g.h`) need MSBuild. |
| Windows Gate 0 and N1–N6 | Windows execution and measurements are pending. |

Do not report Windows verification as done until the checks below run on
Windows.

## Portable C++17 adapter

No WinRT dependency. Mirrors `SerumKit` on macOS:

- `protocol.{hpp,cpp}` — `Props`, `Node`, `Frame`, `Event`, `Effect`,
  `HostInfo`, `Manifest`; `CoreError`.
- `codec.{hpp,cpp}` — binary encode/decode of events, frames, props, host
  info; full frame validation mirroring `core/src/validate.blood`; JSON dump
  with secret redaction (`"<redacted>"`).
- `session.{hpp,cpp}` — `CoreSession`: one mutex per instance, thread enter,
  protocol/manifest checks with missing custom view/effect messages naming
  `"windows"`, trap detection, snapshot/inspect/dispatch/destroy, static
  `fetch_manifest()`.
- `field_sync.{hpp,cpp}` — `FieldSyncModel` (revisions, stale echo, IME
  deferral/adopt).
- `effects.{hpp,cpp}` — `EffectRegistry` allowlist, `EffectExecutor` (one
  terminal result, timeout thread, scope cancel, duplicate-submit ignore,
  unknown kind failure + diagnostic).
- `recovery.hpp` — `RecoveryPolicy` / `RecoveryPlan`.
- `reconciler.{hpp,cpp}` — stale-sequence drop + node add/update/remove/type
  replace diff.
- `mini_json.{hpp,cpp}`, `conformance.{hpp,cpp}` — scenario JSON parser and
  runner through the real ABI against golden frames.
- `tests/test_main.cpp`, `tests/fuzz_decode.cpp` — portable tests and fuzz
  harness.
- `include/serum/serum.h` — generated C ABI header.

### Build with clang++ (verified path on macOS)

See `docs/getting-started.md` §4 or run `./tools/serum test`, which compiles
and runs `build/portable/serum_portable_tests`.

### Build and test the C ABI on Windows

Use a Windows x64 machine with Blood 0.0.28, LLVM with `lld-link`, MSVC,
the Windows SDK, and CMake. The [Blood release](https://github.com/anomalyco/blood/releases/tag/v0.0.28)
publishes the Windows compiler archive and its SHA-256 checksum.

```powershell
New-Item -ItemType Directory -Force -Path build/windows/include/serum | Out-Null
blood build serum.reference.abi --target windows-x64 --release --emit cdylib --emit-header build/windows/include/serum/serum.h -o build/windows/serum.dll
cmake -S adapters/windows -B build/windows-cmake -A x64
cmake --build build/windows-cmake --config Release
ctest --test-dir build/windows-cmake -C Release --output-on-failure --no-tests=error
```

Blood emits `serum.lib` as the DLL's x64 import library. CMake stages
`serum.dll` beside the C++ test executable and CTest runs from the repository
root. The suite covers trap and snapshot recovery, 10,000 serialized
dispatches, and timing for a screen with at least 200 nodes.

## WinUI 3 host (`winui/`)

Design mirrors the macOS host (`SerumKit` + `SerumReference`):

- `ReferenceHost.{h,cpp}` — controller: startup manifest/custom view/effect
  checks naming `"windows"`; session, field models, effect executor
  (`storage.*` → `ApplicationData.LocalSettings`, `secret.*` →
  `PasswordVault`, `http.request` → `HttpClient` HTTPS-only,
  `reference.attention` → `FlashWindowEx` + `MessageBeep`); alive-scope
  computation (`app` + nodes `screen.X`); trap recovery loop (restore snapshot,
  then clean start with bad snapshot kept as `state.bad.srsnap`, max 4
  attempts); 2 s watchdog thread that posts a busy state and a diagnostic
  naming the node without killing the core thread; snapshot persistence to
  `LocalFolder\serum\state.srsnap`.
- `MainWindow.xaml/.{h,cpp}` — WinUI 3 renderer for all 21 kinds:
  - TextBlock, Button (AccentButtonStyle for primary, red foreground for
    destructive, KeyboardAccelerator from `shortcut` with `CmdOrCtrl` →
    Control), TextBox (IME-aware via `TextCompositionStarted/Ended`, reused
    across frames, focus restored), PasswordBox, CheckBox, ComboBox, StackPanel
    with spacing steps, Spacer, ScrollViewer, Image (`ms-appx:///Assets/`),
    ProgressBar, ContentDialog for dialogs/sheets, InfoBar banner,
    Grid + ListView sidebar navigation, custom `reference.status` badge.
  - Windowed list (`count > 200`): fixed-height ScrollViewer containing a
    Canvas of `count * 28` px with only window rows as buttons; scroll offset
    preserved by reusing the ScrollViewer; `ViewChanged` sends debounced
    `range(first, visible)`; clicking a row sends `select(key)`.
  - Taskbar flash HWND obtained through `IWindowNative::get_WindowHandle`.
- `App.xaml/.{h,cpp}` — entry point; `App.xaml.g.h` / `MainWindow.xaml.g.h`
  are generated by the XAML compiler when built in Visual Studio.

### Build steps (unverified, for Windows)

Follow `adapters/windows/README.md` §"WinUI 3 host": create a WinUI 3 Blank
App (C++/WinRT, packaged) project named `SerumReference` in Visual Studio
2022 with Windows App SDK 1.5+, add the `winui/` sources and the portable
`src/*.cpp` files, add include paths `build/windows/include` and
`adapters/windows/src`, link `build/windows/serum.lib`, and package
`serum.dll` alongside the executable. MSBuild generates the XAML code-behind headers.

When that builds, run the reference app and record:

1. Gate 0 Windows rows: app creates a session from the Blood library, renders
   the Form screen, edits text and saves without crashing.
2. Conformance: run the portable test executable on Windows (it covers the
   Windows ABI path with the same Blood library if built on Windows).
3. `docs/accessibility-ime.md` Windows checklist.
4. Perf N1/N4/N5 on the Windows reference machine and N6 binary/package size;
   then remove the "unverified" notes here and in `docs/verification.md`.

## Known gaps (Windows)

- WinUI host never compiled; expect compile fixes on first Windows build
  (XAML namespaces, WinRT include names, `ShowAsync` fire-and-forget warning,
  `IWindowNative` header path).
- `PasswordBox` has no composition events → no IME guard for secure fields.
- Host cell reuse and visual tree rebuild per frame are simple; large
  non-list screens should later use `Reconciler` for incremental updates.
- `http.request` cancellation does not abort the WinRT HTTP operation; late
  results are ignored by the executor.
- No Windows installer/MSIX packaging or signing.
