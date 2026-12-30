# Security and privacy

## Trust boundary

The Blood core is trusted application code compiled into the app's static
library. The host treats every core reply as untrusted input and validates it
before rendering. Platform services (network, storage, secrets) are reachable
only through the effect allowlist registered by the host. The core never talks
to the OS directly.

## Attack surfaces and mitigations

| Surface | Risk | Mitigation | Evidence |
|---|---|---|---|
| Malformed/hostile frame bytes from core | Memory unsafety in host decoder, crashes, rendering bogus controls | Host decoders check bounds, UTF-8, tags, depths, counts; reject unknown kinds/props; validate before render; keep last good frame and assert in debug | Swift `ConformanceTests` tamper/fuzz suite; C++ `test_golden_tamper_and_validation` + `fuzz_decode` (5000 iterations under ASan/UBSan, 0 crashes) |
| Frame with raw style props | Bypassing semantic design/accessibility/host policy | Prop allowlists reject `color`, `font`, `background` etc. in both host validators | Validation tests mutate a golden frame to add `color`; rejected |
| Frame with duplicate node ids or two modals | UI confusion, security dialog spoofing | Validators reject duplicate ids and >1 dialog/sheet | Swift crafted-frame tests; C++ duplicate-id mutation test |
| Text echoed back into a secure field | Secret disclosure on screen or in logs | Core never sends `text` for `secure_field`; validators reject a `text` prop on secure fields; JSON dumps omit it | `test_secret_redaction` (Swift and C++) |
| Secret in effect payloads/diagnostics/snapshots | Secret leakage via logs, snapshots, inspector | `secret.set` value goes only to the registered secret handler; JSON dumps replace `value` with `"<redacted>"` for `secret.*`; snapshots store only revision/length metadata | ABI test `testSecretTokenNeverAppearsInFramesJsonSnapshotsOrInspect`; C++ `test_secret_redaction` checks frame JSON, inspect, snapshot bytes |
| Effect execution abuse (core asks for arbitrary URLs/files/secrets) | Exfiltration, SSRF, reading local files | Effect kinds are an allowlist; unknown kinds fail with a diagnostic and are never retried; `http.request` accepts only `https://`; storage is scoped to a `serum.` prefix in app container preferences; secrets only via platform vault; no filesystem/process/shell effect exists in v0 | Effect executor tests (unknown kind failure), HTTPS-only guard in both platform handlers, allowlist registry |
| Duplicate/forged `effect_result` events | Double-applied results, state confusion | Executor emits exactly one terminal result per request; late handler completions and duplicate submits are ignored | `EffectExecutorTests`, portable `test_effects` (late finish, duplicate submit, timeout then success ignored) |
| Out-of-order/stale frames | UI showing old state over new | Sequence must increase strictly; reconciler drops stale/equal frames; relaunch resets sequence and reconciler reset is explicit | Reconciler tests in Swift and C++ |
| Huge/deep trees (DoS) | Stack overflow or UI freeze from malicious core | Limits: node depth ≤ 64, props depth ≤ 16, nodes ≤ 10000, list visible window ≤ 1000, effects timeout clamped 1..600000 ms; decoder rejects beyond limits | Frame validation tests; core constants |
| Core trap | Process abort / stuck state | Traps are caught via per-thread trap record; host destroys session, restores last healthy snapshot; repeated trap starts clean and keeps bad snapshot; retry bounded to 4 | ABI trap tests (Swift/C++), AppModel recovery path, Gate 0 spike trap check |
| Slow/hung dispatch | UI appears frozen; user cannot tell if core is alive | 2 s watchdog shows busy state and logs diagnostic naming the node; never kills the core thread | AppModel watchdog test (`watchdogMs = 1`, 2 MB busy handler); C++ ReferenceHost watchdog (unverified build) |
| Corrupt snapshot file | Crash on launch or persistent trap on restore | Invalid/future snapshot ignored → start clean; snapshot schema version checked; trap on restore → clean start + bad snapshot kept separately | v1 migration, invalid/future snapshot tests in both adapters; trap-policy tests |
| Concurrent calls to one handle | Data races, UB in core | Host serializes calls (actor/queue + mutex); 8 threads × 25 dispatches tests in Swift and C++ | `testCallsFromSeveralThreadsAreSerializedAndStateStaysCorrect`, `test_multithread_serialization` |
| Protocol confusion with another app build | Undefined behaviour on mismatched wire formats | `serum_protocol_version()` handshake (1) and manifest `protocol` check refuse mismatches | `CoreSession` init test with wrong protocol; manifest tests |
| Missing custom view/effect | Silent fallback to unsafe default | Startup is refused with a message naming the missing item and platform | Swift and C++ startup tests |
| Windows-specific: WinRT handlers | Not compiled/run | Code review only; `PasswordVault`, `LocalSettings`, `HttpClient` HTTPS-only check | Unverified — see `docs/verification.md` |

## Privacy

- **Data collected**: none. Serum has no telemetry, analytics or crash
  reporting. The reference app's only network action is user-initiated
  `http.request` to an HTTPS endpoint chosen in the UI (default example URL).
- **Local data**: form fields, theme, navigation path, list window and
  counters in the app's snapshot file (`Application Support/Serum Reference/
  state.snap` on macOS; `ApplicationData\LocalFolder\serum\state.srsnap` on
  Windows). A bad snapshot from trap recovery is saved separately as
  `state.bad.snap`/`state.bad.srsnap`.
- **Secrets**: the API token goes to the platform secret store (macOS Keychain
  generic password item, service `com.serum.reference`; Windows
  `PasswordVault` resource `serum.reference:<key>`). It is never written to
  the snapshot, inspect JSON, logs, or the UI (secure field shows dots only).
  The reference app stores only `token_rev` and `token_len` in state.
- **Network**: only HTTPS; plain `http://` and other schemes are rejected
  before any request. Requests use ephemeral/no-cache configuration on macOS.
- **Permissions**: no camera, microphone, location, contacts, files or
  automation permissions are requested. macOS App Sandbox is not enabled in
  the ad-hoc bundle; a distributed app should add sandbox entitlements
  (network client, keychain access) and notarization.

## Secret redaction details

- `json_dump` / `serum_inspect`: for any effect whose kind starts with
  `"secret."`, the prop named `value` is replaced by the string
  `"<redacted>"`.
- Secret field nodes (`secure_field`) never carry a `text` prop in frames;
  inspect output shows only label/revision metadata.
- The snapshot state stores `token_len` and `token_rev`; the token itself is
  not serialized.
- Host diagnostics never print effect payloads; an unknown effect diagnostic
  names only the kind and platform.

## Residual risks / open security work

1. Windows host is unverified; its WinRT handlers need a security review and
   tests on Windows.
2. The SwiftUI host links the Blood static library without App Sandbox or
   hardened runtime entitlements (ad-hoc local build). Distribution builds
   should enable hardened runtime, sandbox, network client, and Keychain
   access-group entitlements, then be notarized.
3. Protocol v1 has no authentication between core and host; both are in the
   same process. If a future version embeds third-party Blood code, effects
   and host callbacks need per-app capability manifests.
4. The C++ `http.request` handler starts a WinRT async operation per request;
   cancellation marks the request but does not abort the underlying HTTP
   operation. Results are ignored after cancel/timeout, but the connection may
   finish in the background. Revisit with `HttpClient` cancellation tokens.
5. Denial-of-service via a huge number of effects per frame is bounded only
   by frame validation limits on node count; consider an explicit max effect
   count per frame in a future protocol revision.
