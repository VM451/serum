# Performance budgets and measurements

## Reference machines (recorded before measuring)

| Role | Machine | Toolchain |
|---|---|---|
| Build + macOS host measurements | Apple M2, 8 GB RAM, macOS 27.0.1 (arm64) | Blood 0.0.28, Apple Swift 6.4.4, Apple clang 21.0.0 |
| Windows measurements | **Not available** | Windows 10/11 + MSVC + Windows App SDK 1.5 (not run) |

All numbers below come from the macOS machine above. They are debug-build
measurements of the host logic (the Blood static library is a release build).
They are not representative of an on-screen run loop or of Windows hardware.

## Budgets

| ID | Budget (as tested) | Status |
|---|---|---|
| N1 | dispatch + encode on a 200+ node screen: p95 < 4 ms | Measured, passes (Swift and C++ adapters) |
| N2 | typing / edit responsiveness on screen | **Not measured** (needs on-screen instrumented run; host-side field sync logic is unit-tested, see `FieldSyncTests`) |
| N3 | 10,000-row list scrolling / window request responsiveness on screen | **Not measured** on screen; windowing correctness is tested (rows window, range events, 10k dispatch — see `AppModelTests`, portable tests); N1 covers the list screen dispatch cost (221 nodes) |
| N4 | cold start to first screen: p95 < 1 s | Measured host-side, passes |
| N5 | no continuing memory growth over 10,000 dispatches | Measured, passes (drift < 4 MiB tolerance; observed 48 KiB) |
| N6 | distribution size | **Not signed off**. Recorded proxies below; no Windows binary exists yet |

## Measurements (latest run, from `./tools/serum test`)

### N1 — dispatch + encode, 221-node Lab screen

500 iterations after 50 warm-ups, Swift debug tests (`swift test --filter PerfTests`):

```
PERF N1 nodes=221 iterations=500 p50=1.170ms p95=1.270ms max=1.518ms budget=4.000ms
```

Portable C++17 adapter (O1, same Blood library, 300 iterations):

```
perf N1 (C++ adapter) nodes=221 p50=0.219ms p95=0.285ms budget=4.000ms
```

How: `select("nav", key: "lab")` renders all 21 component kinds plus the status
badge (221 nodes). Each sample wraps `serum_dispatch` (`lifecycle("tick")`)
including argument validation, binary encode/decode, validation, effect
planning and the host wrapper. p95 is 1.27 ms (Swift debug) / 0.29 ms (C++
O1), both below the 4 ms budget.

### N4 — cold start to first screen

15 runs of create session + `lifecycle("start")`:

```
PERF N4 cold_start median=0.25ms p95=0.32ms budget=1000.000ms
```

How: `serum_create` + first `serum_dispatch` (host info encode, protocol
check, manifest check, state init, first frame). It excludes process launch,
dynamic loader, SwiftUI window creation and the first AppKit layout pass;
those are part of an on-screen cold start that was not separately instrumented.

### N5 — memory over 10,000 dispatches

Alternating toggle change / focus / submit on the form screen, 600 warm-up
dispatches, resident set sampled every 1000 dispatches, then 1000 more
dispatches:

```
PERF N5 baseline=104185856 mid=104267776 peak=104316928 after=104316928 growth_after_mid=49152 bytes
```

Growth from the mid-point to after the extra 1000 dispatches is 49,152 bytes
(48 KiB), under the 4 MiB tolerance for allocator noise. State is verified
correct after the 10,000 dispatches. Baseline includes the test process and
SwiftUI-linked test bundle; only growth matters.

### N6 — distribution size (recorded proxies)

| Artifact | Size |
|---|---|
| `build/macos/libserum.a` (Blood core + ABI + reference app, release) | 1,014,968 bytes (~0.97 MiB) |
| `dist/Serum Reference.app/Contents/MacOS/SerumReference` (release, stripped Swift binary) | 1,686,624 bytes |
| `dist/Serum Reference.app` bundle (ad-hoc signed) | 1,689,753 bytes |
| Golden frames (`conformance/golden`, 58 files) | ~236 KiB |

No Windows binaries (no Windows toolchain here), so no N6 sign-off.

## What is not measured, and how to measure it

1. **N2 on-screen typing latency**: instrument `serum_dispatch` inside
   `AppModel.submit` and the time from key-down to the text field's last
   `setFrameSize`/render pass in a Release build of the macOS app; repeat on
   reference hardware. Host-side field sync and revision rules are covered by
   unit tests.
2. **N3 on-screen list scrolling**: on the Rows screen, measure time from
   scroll event to updated visible cells and the `range` event round trip;
   count range events per second while flicking.
3. **N4 including process launch**: time from `open` to first-frame callback
   logged by `AppModel` on a release build.
4. **N6 on Windows**: build the WinUI host on Windows, record
   `serum.lib`/DLL and app package size.
5. **Windows N1/N4/N5**: compile the portable adapter with MSVC and add a
   Windows perf test target (the portable test already prints N1).

Known caution: the release `.app` links Blood objects built for macOS 15 while
`Package.swift` declares macOS 14 (linker warnings only). That affects nothing
measured above but should be aligned by setting the deployment target or
rebuilding Blood with an explicit target.
