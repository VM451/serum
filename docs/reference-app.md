# Reference app

The reference app is the v0 acceptance vehicle: one Blood codebase
(`examples/reference`) compiled through `abi/reference_exports` and rendered
by both hosts through the same C ABI.

## Screens (navigation)

| Screen | What it shows |
|---|---|
| **Form** | Name text field (revisioned, IME-guarded), notify toggle, theme picker (System/Light/Dark), API token secure field (`f.token`), Save (`CmdOrCtrl+S`), Clear, Sync status custom view `reference.status`, and a Lab hint. Saving emits `storage.set` + `secret.set`; the token never appears in frames, JSON, inspect or snapshots. |
| **Rows** | 10,000-row list (`count = 10000`, initial window 35 rows at `first = 190` or per scenario), selection by stable key, range requests while scrolling, selection + range status text. |
| **Network** | HTTPS `http.request` (GET `https://example.com/`) with loading progress, success/failure/timeout states, and cancel-on-leave (leaving the screen emits `effect_result cancelled` handling / drops the request). |
| **Lab** | All 21 node kinds on one >200-node screen: text styles, buttons (normal/primary/destructive/disabled/shortcuts), fields, toggle, picker, list, stack (vertical/horizontal), spacer, scroll, image, progress (determinate/indeterminate), dialog, sheet, toolbar, menu, navigation, custom badge, plus lifecycle tick tests. |

Other behaviours:

- **Dialogs**: Deleting/clearing opens a dialog node with title, message and
  actions (`action` with key, `dismiss` on close); at most one modal.
- **Appearance**: system light/dark changes dispatch lifecycle `appearance`;
  the core stores it and the host uses system semantic colours.
- **Locale**: lifecycle `locale`; host info `locale` shown in root props.
- **Persistence**: snapshot schema v2 (`name`, `name_rev`, `notify`, `theme`,
  `path`, list window/selection, counters, messages); v1 migration on load;
  relaunch restores the form, theme, rows window and selection.
- **Trap recovery**: Debug menu (macOS) triggers a simulated core trap
  (`debug_trap` event), which exercises restore-from-snapshot, repeated-trap
  clean start, bad-snapshot retention and the retry counter.
- **Watchdog**: dispatch busy > 2 s shows the busy overlay and logs a
  diagnostic naming the node.
- **Debug inspector**: `serum_inspect` JSON shown in a sheet (macOS) and
  printable via `serum inspect <screen>`; secret values redacted.

## Components (21 node kinds)

root, text, button, text_field, secure_field, toggle, picker, list, stack,
spacer, scroll, image, progress, dialog, sheet, toolbar, toolbar_item, menu,
menu_item, navigation, custom.

Component builders and prop allowlists live in `core/src/components.blood`,
`core/src/validate.blood` and `core/src/protocol.blood`; host mapping is in
`abi/PROTOCOL.md` §4 and `docs/adapters.md`.

## Effects (allowlist)

Built-in: `http.request`, `storage.get`, `storage.set`, `storage.remove`,
`secret.get`, `secret.set`, `secret.delete`.
Custom: `reference.attention` (Dock attention + sound on macOS; taskbar flash
+ beep on Windows, unverified).

The core schedules effects with `request_id`, `timeout_ms` and `scope`
(`app`, `screen.network`); hosts guarantee exactly one terminal result and
cancel effects whose screen scope disappears.

See `abi/PROTOCOL.md` §5 and `docs/adapters.md` §5.

## Host features (macOS)

- SwiftUI app with AppKit-backed text fields (IME-aware) and windowed
  `NSTableView`.
- Native toolbar (Save), navigation split view, alerts, sheet inspector,
  banners for notifications and busy state.
- Effect handlers: `URLSession` (HTTPS-only, ephemeral config), `UserDefaults`
  (`serum.` prefix), Keychain generic password (`com.serum.reference`),
  attention (Dock + sound).
- Snapshot store under Application Support (`state.snap`, `state.bad.snap`)
  with debounced persist and flush on quit/close/background.
- Debug menu: inspector, print tree JSON, simulate core trap.
- Startup error view showing the message and `Platform: macos` when a custom
  view/effect is missing.

## How it is tested

| Area | Tests |
|---|---|
| App logic | `examples/reference/src/reference_tests.blood` (15 tests, run by `blood test`) |
| Conformance | `conformance/scenarios/01…08` → golden frames → Swift `ConformanceTests` and portable C++ tests through the real ABI |
| Host model | `AppModelTests` (16): fields, watchdog, recovery-safe flows, persistence, list range, HTTP result handling, appearance, dialogs |
| ABI | `ABITests` (10): traps, snapshots, migration, secrets, threads |
| Windows portable | `adapters/windows/tests/test_main.cpp`: same conformance + host logic in C++ |
| Performance | `PerfTests` (N1, N4, N5) |

## What is not verified for the reference app

- No on-screen visual review (layout, focus, dialogs, scroll feel).
- No real IME/accessibility passes (see `docs/accessibility-ime.md`).
- Live network call to `https://example.com/` was not observed in the app;
  HTTP paths are tested with mocked handlers at the model level and the
  HTTPS-only rejection is implemented in both hosts.
- Windows WinUI rendering of these screens is unverified.
