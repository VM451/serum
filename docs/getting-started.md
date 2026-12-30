# Getting started

This guide takes a clean macOS machine to a running Serum app. Other platform
hosts are documented in `docs/windows.md` (WinUI 3, not yet verified on
Windows), `adapters/ios/README.md` (unsigned arm64 cross-build verified),
`adapters/linux/README.md` (source only), `adapters/android/README.md`
(Material 3 source only), and `adapters/web/README.md` (185 KB WASM build and
Node conformance tests verified; browser QA open).

## 1. Install the pinned toolchain

Serum pins Blood **0.0.28**. Install it and confirm the version:

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood --version
# blood 0.0.28 (#43475fb3, store vintage #b6a0044a)
```

The `serum` CLI looks for Blood in `$BLOOD`, `~/.blood/bin/blood`, then `PATH`.

You also need:

- Apple Silicon and Xcode 27 with the macOS 27 SDK for the current build and
  validation workflow. Blood's arm64 library has a macOS 15 deployment floor.
- Python 3 for the CLI (`/usr/bin/python3` is enough)

Check everything at once:

```sh
./tools/serum doctor
```

## 2. Build

From the repository root:

```sh
./tools/serum build
```

This runs:

1. `blood build serum.reference.abi --release --emit staticlib --emit-header ...`
   producing `build/macos/libserum.a` and `build/macos/serum.h`
2. copies them into `adapters/macos/Vendor/` and `adapters/macos/Sources/CSerum/include/`
3. `swift build -c release` in `adapters/macos`
4. packages and ad-hoc signs `dist/Serum Reference.app`

The equivalent raw commands are:

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood build serum.reference.abi --release --emit staticlib \
  --emit-header build/macos/serum.h -o build/macos/libserum.a
cp build/macos/libserum.a adapters/macos/Vendor/libserum.a
cp build/macos/serum.h adapters/macos/Sources/CSerum/include/serum.h
cd adapters/macos && swift build -c release
```

## 3. Run

```sh
./tools/serum run
# or open the packaged bundle:
open "dist/Serum Reference.app"
```

The reference app starts on the **Form** screen. Use the sidebar to switch
between Form, Rows (10,000-row windowed list), Network and Lab; use `Cmd+,`
or the Debug menu for the tree inspector and a simulated core trap.

## 4. Test and verify

```sh
./tools/serum test          # blood check + blood test, swift test, portable C++ tests
./tools/serum conformance   # regenerate goldens and run Swift + C++ conformance suites
./tools/serum verify        # F1 type-error check, decoder fuzz, blood check
./tools/serum perf          # N1/N4/N5 measurements
```

Individual suites:

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood check                                  # type-check workspace
blood test                                   # Blood tests (core, reference app, exports)
blood run conformance/gen -- conformance/scenarios conformance/golden
(cd adapters/macos && swift test)
(cd adapters/macos && swift test --filter PerfTests)
```

Portable C++ adapter tests on macOS:

```sh
clang++ -std=c++17 -O1 \
  -I adapters/windows/include -I adapters/windows/include/serum -I adapters/windows/src \
  adapters/windows/src/protocol.cpp adapters/windows/src/codec.cpp \
  adapters/windows/src/session.cpp adapters/windows/src/field_sync.cpp \
  adapters/windows/src/reconciler.cpp adapters/windows/src/effects.cpp \
  adapters/windows/src/mini_json.cpp adapters/windows/src/conformance.cpp \
  adapters/windows/tests/test_main.cpp build/macos/libserum.a \
  -o build/portable/serum_portable_tests
./build/portable/serum_portable_tests .
```

On Windows, use the [Blood DLL and CMake workflow](windows.md#build-and-test-the-c-abi-on-windows).

## 5. Create a new app

```sh
./tools/serum new myapp
cd apps/myapp
../../tools/serum build
../../tools/serum run
```

`serum new` scaffolds a workspace app from the reference app:

- `apps/myapp/workspace.blood` members are registered in the root
  `workspace.blood` (`apps/myapp/app`, `apps/myapp/abi`)
- `apps/myapp/app/` is a Blood package (`myapp`) with the state/update/view
  logic copied from `examples/reference`
- `apps/myapp/abi/` exports the `myapp.abi` package with the `serum_*` C ABI
- `apps/myapp/serum.json` tells the CLI which packages to build

The shared Swift host package (`adapters/macos`) links whichever Blood
static library the CLI copies into `Vendor/libserum.a`, so the same Swift
shell runs the new app. Edit the Blood files, rerun `serum build`, and the app
runs your logic. The shell expects the manifest's custom view
`reference.status` and custom effect `reference.attention` to stay declared
until you also edit the Swift host.

## 6. Inspect a screen

```sh
./tools/serum inspect form
./tools/serum inspect rows | python3 -m json.tool | head -40
```

`serum inspect` runs the `SerumInspect` Swift target, creates a session,
navigates to the named screen and prints `serum_inspect` JSON (the UI tree).
Secret field text is never present.

## Troubleshooting

- **`blood` not found**: install 0.0.28 and export `PATH="$HOME/.blood/bin:$PATH"`.
- **Linker warning about macOS 15 vs 14**: the Blood toolchain emits objects
  with deployment target 15.0 while `Package.swift` declares macOS 14.
  Treat macOS 15 as the runtime floor.
- **`serum new` says "outside the Serum checkout"**: scaffolded apps live
  under `apps/<name>` in this workspace so Blood can resolve workspace members.
- **App bundle is not notarized**: the bundle is ad-hoc signed for local use
  only. Gatekeeper may require right-click → Open on other machines.
