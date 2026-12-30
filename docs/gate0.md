# Gate 0 — toolchain feasibility (Blood core + C ABI + native host)

Question: can Blood 0.0.28 build a reusable library with a stable C ABI,
expose opaque state handles, catch traps without killing the process, and be
driven from a native Swift host?

## Result: PASS on macOS (pinned Blood 0.0.28)

Evidence recorded before the main implementation, kept outside the repository
at `/tmp/gate0/` on the build machine:

- `serum_spike/` — a Blood package exporting `spike_version`,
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

## Limits of Gate 0 evidence

- Run on macOS only. The Windows C ABI/toolchain path was not part of Gate 0
  and is not verified (see `docs/windows.md`).
- No Windows machine was available for cross-compilation checks.
