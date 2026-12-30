# Serum protocol v1

Status: v0 implementation. `serum_protocol_version()` returns `1`; snapshot
schema version is `2`. Protocol version and snapshot version are independent.

All multi-byte integers are little-endian. There is no padding or alignment.
All text is UTF-8 with an explicit `u32` byte length; decoders must reject
invalid UTF-8 (overlong forms, surrogates, values above U+10FFFF). Booleans are
one byte, `0` or `1`.

## 1. C ABI

Header: `abi` release output `serum.h` (copied to
`adapters/macos/Sources/CSerum/include/serum.h` and
`adapters/windows/include/serum/serum.h`).

```c
uint32_t serum_protocol_version(void);
uint8_t *serum_app_manifest(uint64_t *out_len);
uint64_t serum_create(const uint8_t *host_info_ptr, size_t host_info_len,
                      const uint8_t *saved_snapshot_ptr, size_t saved_snapshot_len);
uint8_t *serum_dispatch(uint64_t handle, const uint8_t *event_ptr, size_t event_len,
                        uint64_t *out_len);
uint8_t *serum_snapshot(uint64_t handle, uint64_t *out_len);
uint8_t *serum_inspect(uint64_t handle, uint64_t *out_len);
void serum_release(uint8_t *p);
void serum_destroy(uint64_t handle);
```

Embedding helpers emitted by the Blood toolchain alongside the exports:

```c
int32_t blood_thread_enter(void);
void blood_thread_leave(void);
int32_t blood_last_trap_code(void);
const char *blood_last_trap_msg(void);
```

### Call rules

1. **Handshake first.** `serum_protocol_version()` must equal the host's
   compiled protocol version (1) before any other call. A mismatch refuses
   startup.
2. **Buffers.** Functions returning `uint8_t *` allocate with libc `malloc`.
   `out_len` receives the byte length, or `0` when the call is refused (NULL
   pointer may also be returned). The caller copies the bytes and frees the
   buffer with `serum_release(p)` (`NULL` is accepted).
3. **Serialization.** The host serializes every call on one core queue.
   Adapters add a mutex on top so accidental concurrent calls are safe; the
   core's per-instance state is a shared hot-box handle and is not internally
   locked.
4. **Trap record.** Every foreign thread calls `blood_thread_enter()` before
   its first call and `blood_thread_leave()` when done. After each Serum call
   the adapter reads `blood_last_trap_code()`. Non-zero means the core trapped
   (or refused the call); `blood_last_trap_msg()` names the fault. The process
   does not abort on a trap. The host must discard the failed call's result.
5. **`serum_create(host_info, saved_snapshot)`** returns the instance handle,
   or `0` when host info is invalid or allocation fails. An invalid, corrupt or
   future-version saved snapshot is **not** a create failure: the app starts
   clean and the event is logged by the host. Creating a session with a handle
   that is not open must be avoided by hosts; `serum_destroy` is idempotent and
   safe on a stale handle.
6. **`serum_dispatch(handle, event)`** returns the next full `Frame`. Unknown
   handle, closed handle, malformed event or rejected event return NULL with
   `out_len = 0`. A deterministic core trap returns NULL with a non-zero trap
   record.
7. **`serum_snapshot(handle)`** returns `SRSNAP` + `u16 version` + payload
   (section 6). Snapshots never contain secret field values.
8. **`serum_inspect(handle)`** returns a JSON dump of the current screen tree
   for the debug inspector. Secret field values are shown as `"<redacted>"`;
   effect payloads of secret kinds redact the `value` prop.
9. **`serum_app_manifest()`** returns `Props` bytes with:
   `name` (str), `protocol` (u64 = 1), `snapshot_version` (u64 = 2),
   `custom_views` (list<str>), `custom_effects` (list<str>),
   `builtin_effects` (list<str>: `http.request`, `storage.get`,
   `storage.set`, `storage.remove`, `secret.get`, `secret.set`,
   `secret.delete`).
10. **`serum_destroy(handle)`** ends an instance; calling it twice or with a
    stale handle is a no-op. The host must not use a destroyed handle.

### Startup checks

The host must register a native implementation for every name in
`custom_views` and `custom_effects`. A missing custom view fails startup with
a message naming the view **and the platform** (`macos` / `windows`), e.g.
`Missing custom view 'reference.status' for platform windows`. A missing custom
effect fails startup the same way. Built-in effects are optional per host; an
effect the host has not registered fails its request (never silently drops).

## 2. Host info

`host_info` is `Props` bytes:

| Key | Type | Required | Rule |
|---|---|---|---|
| `platform` | str | yes | non-empty, e.g. `macos`, `windows` |
| `locale` | str | no | default `en-US`, non-empty, e.g. `en-US`, `th-TH` |
| `appearance` | str | no | `light` or `dark`, default `light` |
| `text_scale` | u64 | no | percent 50–300, default 100 |
| `reduce_motion` | bool | no | default false |
| `high_contrast` | bool | no | default false |

Invalid host info makes `serum_create` return `0`.

## 3. Events

```
Event := u8 version (=1)
         str node        // target node id, or "app" for lifecycle/effect/trap
         u8 kind         // tag below
         Props payload
```

| Tag | Kind | Payload |
|---|---|---|
| 1 | press | none |
| 2 | change | text field: `revision` u64, `text` str; toggle: `checked` bool; slider: `value` u64 |
| 3 | submit | none (text field submit / Enter) |
| 4 | focus | none |
| 5 | select | `key` str |
| 6 | range | `first` u64, `visible` u64 |
| 7 | dismiss | none |
| 8 | action | `key` str |
| 9 | back | none |
| 10 | lifecycle | `name` str + extras (`appearance` str, `locale` str, `resumed` etc.) |
| 11 | effect_result | `request_id` u64, `status` str, `result` nested Props |
| 12 | debug_trap | `trigger` str (host-initiated deterministic trap test) |

Lifecycle names used by the reference app: `start`, `resume`, `appearance`
(extra `appearance`), `locale` (extra `locale`), `background`, `foreground`,
`tick` (test/timer). Unknown events or unknown node ids are rejected: dispatch
returns NULL and the host logs an `InvalidEvent` diagnostic; no frame is
emitted.

`effect_result` statuses: `success`, `failure`, `cancelled`, `timeout`.
Exactly one result event per effect request is valid; hosts must emit exactly
one terminal result (section 5).

## 4. Frames

```
Frame := u8 version (=1)
         u64 sequence
         Node root
         u32 effect_count
         Effect[effect_count]

Node  := str id
         u8 kind            // 1..21, table below
         Props props
         u32 child_count
         Node[child_count]
         u8 event_count
         u8 event_tags[event_count]

Effect := u64 request_id
          str kind
          u32 timeout_ms
          str scope
          Props payload
```

`sequence` starts at 1 after create and increases by exactly 1 for every
accepted event. After restoring a snapshot on relaunch, the new instance
starts its sequence at 1 again. Hosts must reject stale frames (sequence less
than or equal to the last applied sequence) — the Swift and C++ adapters do
this with a `Reconciler`.

### Node kinds

| Tag | Kind | Purpose / native mapping (macOS / Windows) |
|---|---|---|
| 1 | root | screen container (contains toolbar, navigation, menu, dialog, sheet) |
| 2 | text | Text / TextBlock using semantic text style |
| 3 | button | Button / Button (role + emphasis styles, optional shortcut) |
| 4 | text_field | NSTextField / TextBox (revisioned, IME-aware) |
| 5 | secure_field | NSSecureTextField / PasswordBox (text never leaves host) |
| 6 | toggle | Toggle / CheckBox |
| 7 | picker | Picker menu / ComboBox |
| 8 | list | NSTableView (windowed above 200 rows) / ListView or virtualized Canvas |
| 9 | stack | VStack/HStack / StackPanel |
| 10 | spacer | flexible space |
| 11 | scroll | ScrollView / ScrollViewer |
| 12 | image | Image (asset name + alt + size token) |
| 13 | progress | ProgressView linear / ProgressBar |
| 14 | dialog | modal alert / ContentDialog (at most one open) |
| 15 | sheet | sheet / dialog surface |
| 16 | toolbar | toolbar container (items rendered as toolbar buttons) |
| 17 | toolbar_item | toolbar button |
| 18 | menu | menu container |
| 19 | menu_item | menu entry |
| 20 | navigation | NavigationSplitView sidebar + detail |
| 21 | custom | host-registered native view by `name` |

### Props encoding

```
Props := u32 count
         (str key, Value)*count

Value := u8 tag, then:
  1 bool    -> u8 (0 or 1)
  2 u64     -> u64
  3 i64     -> i64 (two's complement, 8 bytes)
  4 str     -> str
  5 bytes   -> u32 len, u8[len]
  6 strList -> u32 count, str[count]
  7 u64List -> u32 count, u64[count]
  8 table   -> u32 count, Props[count]
  9 nested  -> Props
```

`str := u32 byte_len, u8[byte_len]` (UTF-8).

Host decoders accept duplicate keys with first-wins (the core can produce
ordered duplicate keys through its `Props` list; validators rely on lookup
semantics), and treat component choice props as optional so that future
optional fields do not break older hosts.

### Validation rules enforced by hosts (mirroring the core)

- Frame version is 1; props value tags are 1..9; prop nesting depth ≤ 16;
  node depth ≤ 64; node count ≤ 10000.
- Node ids are unique within a frame; the root must have id `root` and kind
  `root`.
- Only props in the per-kind allowlist are accepted; raw style props such as
  `color`, `font`, `background` are rejected (semantic tokens only).
- Text prop `text` must not appear on a `secure_field` node.
- Every interactive node has a non-empty accessible name (`label`, or `text`
  for text, `alt` for image, `title` for dialog; custom nodes use
  `accessibility_label`).
- At most one `dialog`/`sheet` node (`MODALS_ALLOWED = 1`).
- Choice props must be one of their allowed literal values.
- A host that validates a frame and fails must keep the last good UI, log a
  diagnostic and (in debug builds) assert; it never renders a partially valid
  frame.

### Component props (reference app usage)

The core builds all nodes (`core/src/components.blood`); hosts render these
props and must not invent behaviour:

- **text**: `text`, `style` ∈ {`title`, `subtitle`, `headline`, `caption`,
  `mono`, `body`}.
- **button**: `label`, `role` ∈ {`normal`, `primary`, `destructive`},
  `emphasis` ∈ {`normal`, `primary`}, `enabled` bool, `shortcut` string
  (e.g. `CmdOrCtrl+S`; hosts map `CmdOrCtrl` to Command on macOS and Control
  on Windows).
- **text_field**: `label`, `placeholder`, `text`, `revision` u64, `enabled`.
  Optional secure extras: none. `secure_field` has `label`, `placeholder`,
  `revision`, `enabled` — **no text**.
- **toggle**: `label`, `checked`.
- **picker**: `label`, `selected`, `options` table of `{key, label}`.
- **list**: `label`, `count`, `first`, `rows` table of `{key, label}`
  (optional row detail), `selected`, windowing flags. For `count > 200` the
  table contains only the window (`first` .. `first + rows - 1`) with
  overscan; the host sends `range` events while scrolling.
- **stack**: `direction` ∈ {`vertical`, `horizontal`}, `spacing` step
  0..6 → `[0, 4, 8, 12, 16, 24, 32]` points. Nodes with id `screen.*` are
  screen roots and add 16 pt padding.
- **navigation**: `items` table `{key, label}`, `path` list<str> (first entry
  is the current screen); children are the detail content.
- **dialog**: `title`, `message`, `actions` table `{key, label, role}`;
  children optional. Emits `action` with the chosen key or `dismiss`.
- **custom**: `name`, plus view-specific props. `reference.status`:
  `state` ∈ {`ok`, `busy`, `error`}, `label`, `detail`; `accessibility_label`.
- **list windowing constants**: threshold 200 rows, default visible 20,
  overscan 10, max visible 1000. Hosts clamp `first` to `[0, count-1]` and
  load the window only.

## 5. Effects

Effects are requests in a frame; the host executes them and sends one
`effect_result` event per request. Effect kinds are an allowlist: the host
executes only kinds it registered. Unknown/unregistered kinds produce
`failure` with a diagnostic naming the kind and platform — never a retry and
never silence.

Built-in kinds:

| Kind | Payload | Success result | Notes |
|---|---|---|---|
| `http.request` | `url`, `method` (`GET`/`POST`), optional `body` | `status` u64, `bytes` u64 | HTTPS only; other schemes fail. HTTP 2xx = success; other status = failure. |
| `storage.get` | `key` | `value` str | missing key = failure |
| `storage.set` | `key`, `value` | none | |
| `storage.remove` | `key` | none | |
| `secret.get` | `key` | `value` str | platform secret store |
| `secret.set` | `key`, `value` | none | value goes only to the secret store |
| `secret.delete` | `key` | none | |
| `reference.attention` | none | none | custom effect example (Dock bounce/beep; taskbar flash/beep) |

Guarantees required from the host effect executor:

- **Exactly one terminal result** per request: `success`, `failure`,
  `cancelled` or `timeout`. Duplicate submissions for the same `request_id`
  are ignored; late handler completions after a timeout/cancel are ignored.
- **Per-request timeout**: `timeout_ms` is clamped by the core to
  1..600000 ms; the host emits `timeout` when it expires.
- **Scope cancellation**: effects carry a `scope`. `app` is always alive;
  `screen.X` is alive only while a node with id `screen.X` exists in the last
  applied frame. Leaving a screen cancels its in-flight effects with
  `cancelled`. Unknown scope patterns stay alive.
- **No retries** by the host.

Result event payload: `request_id` u64, `status` str, `result` nested Props
(empty when none).

## 6. Snapshots

```
Snapshot := "SRSNAP" (6 bytes)
            u16 schema_version   (little-endian; currently 2)
            payload              (Props bytes, schema-specific)
```

Schema v2 (`reference` state):

| Key | Type | Notes |
|---|---|---|
| `name` | str | form name text |
| `name_rev` | u64 | text field revision |
| `notify` | bool | toggle |
| `theme` | str | `system` / `light` / `dark` |
| `path` | strList | navigation path (first entry = screen key) |
| `rows_first` | u64 | list window start |
| `rows_visible` | u64 | list window size |
| `rows_selected` | str | selected row key |
| counters and transient messages | various | see `examples/reference/src/state.blood` |

Rules:

- The snapshot **never** contains secret field values, only the secret field
  revision/length metadata (`token_rev`, `token_len`).
- Schema v1 (keys `name`, `notify` only) is migrated on load: missing fields
  take defaults (`name_rev = 0`, `theme = system`, `path = [form]`).
- A corrupt, truncated or future-version snapshot (version > supported) is
  ignored and the app starts clean.
- `serum_snapshot` output is deterministic for identical state (golden tests
  rely on it).
- After restore, a host dispatches lifecycle `resume`; the response reflects
  the restored state.

## 7. Inspect JSON (debug inspector)

`serum_inspect` returns one JSON document:
`{"version":1,"sequence":<n>,"root":{"id":"root","type":"root","props":{...},"children":[...]}}`.
Prop values map to JSON naturally (bool/number/string/array/object/bytes as
hex string). For `secret.*` effect payloads, prop `value` is replaced with
the string `"<redacted>"`. `secure_field` nodes never include `text`.

## 8. Errors and traps

- The core has deterministic traps (for example the debug trap triggered by
  event kind 12). A trap fails only the current call; the instance is
  considered wedged and must be destroyed and recreated by the host.
- Recovery policy (host): on trap, discard the instance and restore the last
  healthy snapshot; dispatch `resume`. If the restore call traps again, start
  clean (no snapshot) and keep the bad snapshot for diagnosis
  (`state.bad.snap`). A healthy dispatch resets the retry counter. After 4
  failed attempts the host shows a terminal startup error.
- Host-side watchdog: a dispatch that runs longer than 2000 ms shows a busy
  state and logs a diagnostic naming the node. The host never kills the core
  thread.
- Host diagnostics for invalid frames, invalid events, unknown effects and
  failed snapshots never crash the app; debug builds assert on invalid frames.

## 9. Conformance format

- `conformance/scenarios/*.json`: `{ "name": str, "host": {platform, locale,
  appearance}, "snapshot_hex"?: hex, "steps": [ { "name"?: str,
  "relaunch"?: true, "event": { "kind": str, "node": str, "payload"?: {...},
  "extras"?: {...} }, "expect"?: { ... } } ] }`.
- `conformance/golden/`: `index.txt` plus one binary file per step named
  `<scenario>.<step index>.bin`, containing the exact frame bytes produced by
  the Blood generator from the Blood core. Both hosts replay scenarios
  through the real C ABI and compare their frame with the golden frame
  structurally (all fields, prop entries in order, effects in order).
- Expectation keys supported by the generator: `node` (checks props,
  optionally `rows_len`), `node2`, `exists`, `absent`, `effects` (ordered
  list of effect kinds), `json_contains`, `json_not_contains`.
- A `relaunch: true` step takes a snapshot, destroys the instance, creates a
  new one from that snapshot, resets the sequence to 1, and then applies the
  step's event.
