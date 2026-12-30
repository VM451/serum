# Architecture

## One-way data flow

```
            host thread (UI)                       core (Blood, single queue)
  user input ──► Event bytes ──► serum_dispatch ──► update(state, event)
                                                     │
                                                     ▼
  native controls ◄── Frame bytes ◄── validate ◄── view(state) + effects
        │
        └─► Effect request ──► host effect handler (worker) ──► effect_result Event
```

- **Blood owns** application state, the update function, the pure view
  function, component/props construction, text/revision rules, list windowing,
  effect request creation, snapshot schema and migration, validation and JSON
  inspection.
- **The host owns** the window, the main thread and run loop, native controls,
  text field state (including IME composition), scrolling, effect execution,
  platform services (network, storage, secrets, attention), persistence of
  snapshots, the watchdog, trap recovery and custom view rendering.
- Frames are full immutable trees (not diffs). The host may reconcile by node
  id; the adapters include a reconciler (`Reconciler`) that rejects stale
  sequences and reports added/updated/removed/replaced node ids.

## Repository layers

| Layer | Location | Responsibility |
|---|---|---|
| Protocol types & constants | `core/src/protocol.blood` | tags, limits, effects, `Props`/`Node`/`Frame`/`Event`/`HostInfo` |
| Binary codec | `core/src/codec.blood` | encode/decode events, frames, host info, props; strict UTF-8 and bounds checks |
| Validation | `core/src/validate.blood` | per-kind prop allowlists, unique ids, accessible names, no text on secure fields, modal limit, semantic-only styles |
| Components | `core/src/components.blood` | builders for all 21 node kinds and semantic tokens |
| List windowing | `core/src/list.blood` | threshold 200, window clamp, overscan, range handling, stable keys |
| Text/revision | `core/src/text.blood` | revision rules, stale-echo rejection, IME guard helpers |
| Effects builders | `core/src/effects.blood` | effect payloads, timeouts, scopes, effect result parsing |
| JSON dump | `core/src/json.blood` | inspect JSON with secret redaction |
| Generic ABI engine | `abi/src/engine.blood` | handle table, create/dispatch/snapshot/inspect/destroy, trap isolation, manifest |
| App exports | `abi/reference_exports/src/exports.blood` | `serum_*` C ABI exports for the reference app |
| Reference app | `examples/reference/src/` | state, update, view, tests |

## ABI and trap isolation

Each instance is a shared hot-box handle (`std.hot.try_box_new_shared`)
holding the app state behind the generic engine. `serum_create` decodes host
info and returns a handle; invalid host info returns 0. Each exported call
enters the Blood runtime on the calling foreign thread (`blood_thread_enter`
is called by the host once per thread), checks the protocol and dispatches
through the generic engine.

Blood traps are recorded per thread (`blood_last_trap_code` /
`blood_last_trap_msg`) instead of aborting the process. Every adapter checks
the trap record after every ABI call and raises a typed error:

- `CoreSession` (Swift) / `CoreSession` (C++) wraps the eight exports.
- All calls are serialized: Swift uses an actor plus a dispatch queue; C++
  uses a mutex and a thread guard.
- If the trap record is non-zero after a call, the adapter returns a
  `CoreError.trap` (Swift) / `CoreError::Kind::Trap` (C++) with the trap code
  and message. Debug traps are triggered before any lock so a trapped call
  cannot leave the session locked.

## Frame validation mirrors

Both hosts validate every frame before rendering. The rules live in three
places that must stay identical:

1. `core/src/validate.blood` — the source of truth for props and structure.
2. `adapters/macos/Sources/SerumKit/BinaryCodec.swift` — decode + validation.
3. `adapters/windows/src/codec.cpp` — decode + validation (same rules; tests
   mutate golden frames to prove rejection).

Golden conformance frames (produced by Blood) are decoded by both hosts and
compared structurally with the live frames from the ABI. This catches drift
between the Blood encoder and host decoders.

## Host model

Both hosts share the same design (Swift `AppModel`, C++ `ReferenceHost`):

1. **Startup**: check `serum_protocol_version()`; read `serum_app_manifest()`;
   verify every custom view and effect is registered (a missing one fails
   startup with a message naming the item and the platform); load the saved
   snapshot; `serum_create`; dispatch lifecycle `start`.
2. **Event intake**: UI callbacks create an `Event` and append it to a FIFO
   queue on the UI thread (Swift actor; C++ UI-thread dispatch). Dispatch is
   serialized.
3. **Frame application**: reconcile (sequence must increase), update field
   sync models, render, cancel effects whose scope is no longer alive, submit
   new effects, snapshot the healthy state into the recovery policy and
   schedule persistence.
4. **Effects**: the executor runs handlers on worker threads and delivers
   `effect_result` events back to the UI thread. Exactly one terminal result
   is emitted per request.
5. **Text fields**: each field has a host-owned `FieldSyncModel` (text,
   revision, composing flag, pending core text). Local edits dispatch
   `change` with the next host revision; core frames apply only if the core
   revision is newer and never during composition. Stale echoes are ignored.
   Secure fields never receive text from the core.
6. **Snapshots**: the latest healthy snapshot is kept in memory; persistence
   is debounced (250 ms macOS, 750 ms timer on Windows) and flushed on quit,
   close and suspend.
7. **Trap recovery**: on a trap, destroy the session, cancel all effects,
   apply `RecoveryPolicy` (restore last snapshot; second trap → start clean
   and keep the bad snapshot) and retry up to 4 times. Start clean dispatches
   `resume`; failure after retries shows a terminal error.
8. **Watchdog**: a 2 s budget per dispatch. A watchdog timer/thread raises a
   busy state and logs a diagnostic naming the node; it never kills the core
   thread.
9. **Debug inspector**: `serum_inspect` JSON, plus a debug trap trigger from
   the Debug menu (macOS) to exercise recovery on demand.

## Lists above 200 rows

Core side (`list.blood`): the list node always carries `count`, `first`,
`rows` (the visible window plus overscan), `selected` and flags. A `range`
event with `first`, `visible` moves the window (clamped to `[0, count-1]`,
`visible` clamped to 1..1000); the response includes only the new window.
Row keys are stable row identifiers; selection is sent by key.

Host side:

- **macOS**: `NSTableView` in a scroll view; the table's row count is the
  core `count`; only the window's rows have cell views; scrolling adjusts the
  scroll position so the visible anchor remains stable, and sends a `range`
  event when the visible range leaves the current window.
- **Windows (unverified)**: fixed-height `ScrollViewer` with a `Canvas` sized
  `count * 28`; only window rows are real controls; `ViewChanged` computes the
  visible range and sends `range` events, debounced by last requested range.

## Windows adapter structure

`adapters/windows/src` is plain C++17 with no WinRT dependency so the protocol
layer, executor, recovery policy, field sync and conformance runner can be
compiled and tested on any platform with a C++17 compiler. `winui/` holds the
Windows App SDK C++/WinRT host (renderer, platform effects, `ReferenceHost`
controller). Its status is documented in `adapters/windows/README.md`;
it is not compiled on macOS.

## Extending the protocol

- New props for an existing kind: add to the core builder/validator, add to
  both host allowlists, keep optional choice props optional in decoders.
- New node kind: add tag 22+ in core, both codecs/renderers, docs and a
  conformance scenario. Never reuse a tag.
- New effect kind: define a built-in name in core, register a handler in both
  hosts' allowlist; custom app effects are declared in the manifest's
  `custom_effects` and implemented by the host.
- Breaking wire changes bump `PROTOCOL_VERSION` in core and the constant in
  both host adapters.
