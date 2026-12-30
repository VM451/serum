# Verification record

Everything below was run on the macOS reference machine (Apple M2, 8 GB RAM,
macOS 27.0.1 arm64, Blood 0.0.28, Swift 6.4.4, Apple clang 21.0.0) in this
checkout. "Not run" items are listed explicitly.

## Automated checks — latest results

| # | Check | Command | Result |
|---|---|---|---|
| 1 | Blood type check | `blood check` | `ok: check` |
| 2 | Blood tests (core, reference app, ABI exports) | `blood test` | `ok listed=0 picked=35 executed=35 passed=35 failed=0 skipped=0 refused=0` (17 core + 15 reference + 3 exports) |
| 3 | Swift test suite | `(cd adapters/macos && swift test)` | 61 tests, 0 failures (ABI 10, AppModel 16, Conformance 8, EffectExecutor 9, FieldSync 7, Perf 3, Reconciler 3, RecoveryPolicy 5) |
| 4 | Conformance (Blood generator) | `blood run conformance/gen -- conformance/scenarios conformance/golden` | `scenarios=8 steps=58 checks=173 failures=0` |
| 5 | Conformance (Swift, through real ABI vs golden frames) | `swift test --filter ConformanceTests` | 8 tests, 0 failures |
| 6 | Conformance (C++ portable adapter, through real ABI vs golden frames) | portable tests | `scenarios=8 steps=58 checks=173 failures=0` |
| 7 | Portable C++ adapter tests | `build/portable/serum_portable_tests .` | `checks=997 failures=0`, `PASS` |
| 8 | F1 type-error negative test | `conformance/type_error.sh` | `rejected type_mismatch: expected u64, found str` (exit 1) |
| 9 | Decoder fuzz (ASan + UBSan on macOS) | `conformance/fuzz_decode.py` | `iterations=5000 rejected=4821 decoded=179 validated=179 crashes=0` |
| 10 | Swift test tamper/fuzz suite | `ConformanceTests.testTamperAndFuzzNeverCrash` | passed (random inputs + mutated golden frames rejected or validated) |
| 11 | `serum` CLI | `./tools/serum doctor`, `build`, `test`, `conformance`, `verify`, `inspect lab`, `new cli_selftest` | all succeeded (see notes) |
| 12 | App bundle launch smoke | `open -n "dist/Serum Reference.app"` then `pgrep` after 4 s | process running (PID observed), no crash report; terminated afterwards |
| 13 | Gate 0 spike | `/tmp/gate0/swifttest` | `gate0 Swift host: PASS` |

Latest full run log: `./tools/serum test` → exit 0; `./tools/serum verify` →
exit 0 (`serum verify: PASS`); `./tools/serum conformance` → exit 0
(`serum conformance: PASS`).

### Swift suite breakdown (61 tests)

```
ABITests             10
AppModelTests        16
ConformanceTests      8
EffectExecutorTests   9
FieldSyncTests        7
PerfTests             3  (N1, N4, N5)
ReconcilerTests       3
RecoveryPolicyTests   5
Total                61  (0 failures)
```

### Performance output from the latest run

```
PERF N1 nodes=221 iterations=500 p50=1.170ms p95=1.270ms max=1.518ms budget=4.000ms
PERF N4 cold_start median=0.25ms p95=0.32ms budget=1000.000ms
PERF N5 baseline=104185856 mid=104267776 peak=104316928 after=104316928 growth_after_mid=49152 bytes
perf N1 (C++ adapter) nodes=221 p50=0.219ms p95=0.285ms budget=4.000ms
```

## What the tests cover

- **Conformance** (`scenarios/01…08`): form edits, save with secret redaction,
  navigation + 10,000-row windowing, dialog lifecycle, HTTP effect flow
  (cancel on screen leave), lifecycle + appearance, snapshot/relaunch, custom
  view + custom effect.
- **ABI tests**: protocol handshake, trap detection and snapshot restore,
  repeated-trap policy, v1→v2 snapshot migration, invalid/future snapshots
  start clean, v2 round-trip, secret token never in frames/json/snapshot/
  inspect, effect result applies saved profile, 8 threads × 25 dispatches
  serialized, destroy idempotent, snapshot file store, missing view/effect
  startup error names platform.
- **Behavior tests**: FieldSync (typing revisions, stale echo ignored,
  overwrite applied, composition deferred/commit/cancel, Unicode samples),
  EffectExecutor (success once, failure, timeout with late result ignored,
  scope cancel, cancel all, unknown kind failure + diagnostic, duplicate
  submit ignored, synchronous finish, registry duplicate throws),
  RecoveryPolicy, Reconciler.
- **AppModel tests** (16): start/render, field edits dispatch with revisions, stale
  frames dropped, watchdog (2 s budget raised by a 2 MB slow handler with
  `watchdogMs = 1`), scope cancellation on navigation, snapshot persist and
  relaunch, v1 migration, dialog action/dismiss, list range/paging, HTTP
  success/failure/cancel paths, appearance change events.
- **Portable C++ tests**: everything above that applies to the C++ layer,
  including manifest/startup checks naming `"windows"`, golden-frame tamper and
  validation mutations (secret text on secure field, raw style prop, duplicate
  node id, blank accessible name), trap restore, snapshot migration, secret
  redaction across json/inspect/snapshot, multithreading (8 × 25), field sync,
  effects, recovery policy, reconciler, N1 timing.
- **Blood tests** (35): core protocol/codec/validate/components/list/text/
  effects/json; reference app state/update/view flows; ABI exports.

## Notes on specific checks

- `serum new cli_selftest` (temporary, removed afterwards): created
  `apps/cli_selftest`, `blood check cli_selftest cli_selftest.abi` passed, and
  `serum build` inside it produced `dist/Cli Selftest.app` (1,691,336 bytes)
  linked against the new app's `cli_selftest.abi` library. The temporary app
  and its `workspace.blood` entries were removed and the reference library was
  rebuilt (`cmp` confirmed `build/macos/libserum.a` equals
  `adapters/macos/Vendor/libserum.a`).
- `serum inspect lab` printed JSON starting with
  `{"version":1,"sequence":0,"root":{"id":"root","type":"root",...`.
- App bundle launch: `open -n "dist/Serum Reference.app"` started process
  `.../dist/Serum Reference.app/Contents/MacOS/SerumReference` and it was still
  running after 4 seconds with no `DiagnosticReports` crash file. The UI was
  not visually reviewed (see below).

## NOT run / not verified

| Item | Status |
|---|---|
| Visual on-screen review of the macOS app (layout, focus rings, dialogs, lists scrolling smoothly) | **Not done.** The app was launched and stayed alive; no screenshot or click-through was taken. |
| VoiceOver / Narrator, keyboard-only traversal, high contrast, reduce motion, text scaling passes | **Not done on screen.** Implementation hooks exist (see `docs/accessibility-ime.md`); manual checklist is open. |
| Real IME composition (Japanese, Chinese, Korean, Thai, Vietnamese) in the app | **Not done on screen.** Logic is unit-tested with Unicode samples and composition state machine; real IME input method interaction is unverified. |
| N2/N3 on-screen latency, N4 including process launch | **Not measured** (see `docs/perf.md`). |
| SwiftCrossUI baseline for Gate 1 | **Not run** (offline/no package fetch; see `docs/gate1.md`). |
| Windows compile of portable adapter with MSVC | **Not done** (built with clang++ on macOS instead). |
| WinUI 3 host compile/run | **Not done.** Source exists in `adapters/windows/winui/`; treat as unverified. |
| Windows Gate 0 rows, Windows perf, Windows accessibility | **Not done** (no Windows machine). |
| MSVC/Windows CMake build | **Not run**; `CMakeLists.txt` written for Windows but only the clang++ command line was exercised. |
| `cmake` build on macOS | **Not run** (`cmake` is not installed on the build host); equivalent clang++ command verified. |
| `serum run` interactive session | **Not exercised** end-to-end (build, tests and app bundle launch were); `serum run` shares the same library build then runs `swift run SerumReference`. |
| `serum perf` CLI output capture | The underlying PerfTests ran and printed the numbers above via `serum test`; the `serum perf` wrapper calls the same filter. |
| N6 size sign-off | Not signed off (proxies only). |
