# Writing a host adapter

A host adapter turns the Blood core's C ABI into a native app. This guide
describes the pieces, using the two shipped adapters as references:

- macOS: `adapters/macos/Sources/SerumKit` (platform-independent logic) and
  `adapters/macos/Sources/SerumReference` (SwiftUI/AppKit UI).
- Windows portable core: `adapters/windows/src` (plain C++17) and
  `adapters/windows/winui` (WinUI 3, unverified).

## 1. Link the core

Build the app's exports package to a static library and header:

```sh
blood build <app>.abi --release --emit staticlib \
  --emit-header <out>/serum.h -o <out>/libserum.a
```

The library exports the eight `serum_*` functions and the Blood embedding
helpers (`blood_thread_enter`, `blood_thread_leave`, `blood_last_trap_code`,
`blood_last_trap_msg`). On Windows the library is `serum.lib` plus its DLL if
built as a shared library; static is preferred.

## 2. Wrap the ABI

A session wrapper should provide:

- `protocol_version()` and `manifest()` (from `serum_protocol_version` and
  `serum_app_manifest`).
- `create(host_info, saved_snapshot, registered_views, registered_effects)`:
  - encode `host_info` as `Props`;
  - verify the manifest's `protocol` equals the host protocol version;
  - verify every manifest custom view/effect has a registration in the host —
    otherwise fail with `Missing custom view '<name>' for platform <platform>`
    (or effect);
  - call `serum_create`; `0` means failure (check the trap record);
- `dispatch(event)`, `snapshot()`, `inspect()`, `destroy()`.

On every call:

1. Enter the thread once (`blood_thread_enter`); leave on thread exit.
2. Serialize calls (actor/queue on Swift, mutex in C++).
3. Check `blood_last_trap_code()` after the call. Non-zero → throw/raise a
   trap error carrying the code and `blood_last_trap_msg()`, and discard the
   result.
4. Copy returned buffers and call `serum_release`.

`serum_create` with a saved snapshot never fails because of the snapshot: the
core ignores invalid/future snapshots and starts clean. `serum_destroy` is
idempotent.

## 3. Decode and validate frames

Mirror the frame format in `abi/PROTOCOL.md`. Before rendering, validate:

- version, bounds, strict UTF-8, boolean bytes;
- prop tags 1..9 and prop nesting depth ≤ 16, node depth ≤ 64, node count ≤
  10000;
- unique node ids, root id/kind;
- per-kind prop allowlist (reject raw style props like `color`, `font`);
- no `text` prop on `secure_field`;
- accessible name non-empty for interactive nodes;
- at most one dialog/sheet;
- choice props in their allowed set (treat optional choices as optional).

If validation fails: keep the last good frame, log a diagnostic, and assert in
debug builds. Never render a partial frame.

Both adapters also have a `Reconciler` that drops frames with a stale
sequence (`<= last applied`) and reports added / updated / removed /
type-replaced node ids for incremental rendering.

## 4. Render with native controls

Use the platform control per node kind (`abi/PROTOCOL.md` §4 has the mapping).
Rules:

- Use semantic props only (`style`, `role`, `emphasis`, `spacing` step) and
  map them to native styles; never accept raw colors or fonts from the core.
- Provide accessibility names from the core's `label` / `text` / `alt` /
  `accessibility_label`; expose control roles natively.
- Text fields are host-owned:
  - keep a `FieldSyncModel` per text field id (text, revision, composing,
    unsynced text, pending core text);
  - local edit → `change` with `{revision: next_host_revision, text}`;
  - frame with text and revision → `apply_core_text(text, revision)`:
    - ignore if `revision <= host_revision` (stale echo);
    - never replace text while composing (defer it);
    - otherwise adopt the core text and revision;
  - IME: `compositionstarted` marks composing; `compositionended` commits:
    send a `change` if the text differs from the last synced text, otherwise
    adopt any deferred core text without sending;
  - secure fields: never receive text from the core; the host keeps the text
    in a secure control and sends changes with revisions.
- Windowed lists: see `docs/architecture.md`; the host owns scroll position
  and sends `range(first, visible)` when the visible range leaves the window;
  selection is sent as `select(key)`.
- Dialogs: render the core's dialog node as a native modal. An action button
  sends `action(key)`; dismissing without an action sends `dismiss`. The core
  removes the dialog node from the next frame.

## 5. Execute effects

Create an allowlist registry mapping effect kind → handler. Register every
built-in you support and every custom effect listed in the manifest.

The executor must guarantee:

- one terminal result per `request_id` (`success`, `failure`, `cancelled`,
  `timeout`), ignoring duplicate submits and late completions;
- per-effect timeout from `timeout_ms`;
- scope cancellation: alive scopes are `app` plus every node id `screen.X`
  present in the latest frame; cancel active effects whose scope is not alive;
- unknown kind → emit `failure` and a diagnostic naming the kind and platform.

Reference handlers:

| Effect | macOS | Windows (unverified) |
|---|---|---|
| `http.request` | `URLSession`, HTTPS-only check, ephemeral config, 2xx → `{status, bytes}` | `Windows.Web.Http.HttpClient`, HTTPS-only, same result |
| `storage.*` | `UserDefaults` under `serum.<key>` | `ApplicationData.LocalSettings` under `serum.<key>` |
| `secret.*` | Keychain generic password (`service = com.serum.reference`) | `PasswordVault` (`serum.reference:<key>`) |
| `reference.attention` | Dock attention request + sound | taskbar `FlashWindowEx` + `MessageBeep` |

Secret values only go to the secret handler. They must never appear in logs,
snapshot files, inspect output or diagnostics. JSON dumps redact `value` for
`secret.*` effects.

## 6. Persist and recover

- Keep the last healthy snapshot from `serum_snapshot` in memory; persist it
  debounced and flush on quit/close/suspend (`state.snap` / `state.bad.snap`).
- On a trap error:
  1. destroy the session and cancel all effects;
  2. `RecoveryPolicy.noteTrap()` → restore last healthy snapshot (or, if a
     restore was already attempted, start clean and keep the bad snapshot);
  3. create a new session, dispatch lifecycle `resume`, apply the frame;
  4. if it traps again, note another trap (clean start) or a restore failure;
     after 4 failed attempts show a terminal startup error.
  A healthy dispatch calls `noteHealthy(snapshot)` which resets the retry
  counter.
- Watchdog: if a dispatch exceeds 2000 ms, show a busy state and log a
  diagnostic naming the node; do not kill the core thread.
- Debug inspector: add a menu action that prints/opens `serum_inspect` JSON,
  and (debug only) a trap trigger dispatching event kind `debug_trap`.

## 7. Custom views and effects

The manifest declares them:

```
custom_views:   ["reference.status"]
custom_effects: ["reference.attention"]
```

Hosts keep a registry of builders by name. `reference.status` renders state
(`ok` / `busy` / `error`), `label` and `detail` as a native badge. Missing
registrations fail startup with the platform name in the error.

## 8. Conformance

Replay `conformance/scenarios/*.json` through your real C ABI:

- create a session with the scenario's host info (`platform`, `locale`,
  `appearance`), optional `snapshot_hex` snapshot and the reference view/effect
  registries;
- for each step: if `relaunch` is true, take a snapshot, destroy, recreate
  from the snapshot and reset the expected sequence to 1; encode the event;
  dispatch; compare the frame with `conformance/golden/<name>.<step>.bin`
  structurally; check expectations;
- run `./tools/serum conformance` to regenerate goldens and run both shipped
  runners (Swift `ConformanceTests` and the C++ portable tests).

The C++ conformance runner (`adapters/windows/src/conformance.cpp`) is a
complete worked example of a host without UI.

## 9. Common pitfalls

- **Trap handling before unlocking**: a trapped call can leave engine locks
  held; the Swift adapter uses a debug-trap fast path before locking, and the
  C++ adapter checks the trap record after the call returns while holding the
  session mutex (safe because the trapped engine does not keep the handle).
- **Sequence after relaunch**: starts again at 1; reset your reconciler.
- **Choice props**: keep them optional in decoders even if the core always
  sends them today.
- **Duplicate prop keys**: decoders take the first occurrence.
- **Large frames**: avoid rebuilding the whole tree per keystroke on big
  screens; rebuild is acceptable for the reference screens (largest fixed
  screen has 221 nodes, lists are windowed).
- **Secrets in diagnostics**: never format effect payloads of `secret.*`
  kinds without redaction.
