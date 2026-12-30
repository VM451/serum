# Serum Web Adapter (HTML5 + WASM)

Plain ES modules, HTML5, CSS3, and WebAssembly adapter for Serum protocol v1. No npm packages, bundler, or runtime dependencies are required.

## Files

- `build-core.sh`: builds `serum.reference.abi` to `dist/serum.wasm` using `blood build --target wasm32-unknown-unknown --release --emit cdylib`.
- `src/protocol.js`: protocol constants, node/event tags, typed `Props` helpers, event constructors, and host info builders.
- `src/codec.js` and `src/validate.js`: binary encoder/decoder, strict UTF-8 and bounds validation, per-kind prop/event allowlists, and JSON dumps with secret redaction.
- `src/field_sync.js`: host-owned text field synchronization with revision tracking and IME composition deferral.
- `src/recovery.js`: frame sequence reconciler, trap recovery policy (4-attempt cap), and snapshot stores.
- `src/effects.js`: allowlisted effect executor and web handlers for `http.request`, `storage.*`, `secret.*`, and `reference.attention`.
- `src/session.js`: WebAssembly ABI session wrapping `blood_alloc`/`blood_free` (with fallback detection for `serum_alloc`/`malloc`), `__blood_last_trap_ptr`, `serum_*` exports, and safe `DataView` memory reads.
- `src/renderer.js` and `src/renderer_controls.js`: semantic HTML5 DOM renderer covering all 21 node kinds, keyed `<input>` preservation, paginated lists above 200 rows, native `<dialog>`, keyboard shortcuts, and responsive navigation.
- `src/main.js`, `index.html`, `styles.css`: app shell and controller with light/dark system tokens, reduced-motion, high-contrast, tablet layout (`600-1024px`), and `>= 44x44px` controls.
- `tests/conformance.test.mjs`: Node.js (`node --test`) conformance and unit test suite.

## Build, serve, and test

Build the WASM core (requires Blood `0.0.28` and `wasm-ld`, auto-detected from `BLOOD_WASM_LD`, `PATH`, or rustup toolchains):

```sh
./adapters/web/build-core.sh
```

Optional overrides: `BLOOD=/path/to/blood`, `BLOOD_WASM_LD=/path/to/wasm-ld`, `WASM_STACK_SIZE=<bytes>`.

Serve `adapters/web` over HTTP (browsers block `fetch()` of `dist/serum.wasm` from `file://`):

```sh
python3 -m http.server 8080 -d adapters/web
```

Run tests (Node 20+):

```sh
node --test adapters/web/tests/conformance.test.mjs
```

If `/tmp/serum-web-check/serum.wasm` exists, the suite also runs a live end-to-end WebAssembly session test covering create, start, Thai text dispatch, snapshot, inspect, trap recovery, and restore. Otherwise that single test skips cleanly.

## Security notes

- **Secret storage**: `secret.get`, `secret.set`, and `secret.delete` refuse to persist plaintext secrets in `localStorage` or `sessionStorage`. They return an explicit failure until a server-backed vault or WebCrypto-encrypted store is configured.
- **Network requests**: `http.request` permits `https://` only, restricts methods to `GET|POST|PUT|PATCH|DELETE`, uses `AbortController` for cancellation, and sets `redirect: "manual"` to block uninspected cross-origin or downgrade redirects. Browser CORS policy still applies, so cross-origin servers must send appropriate `Access-Control-Allow-Origin` headers.
- **Trap recovery**: per Blood FFI rules, after a WASM trap the trapped instance is discarded and re-instantiated from the compiled `WebAssembly.Module`. Repeated traps while restoring fall back to a clean start and quarantine the bad snapshot under `localStorage` key `serum.state.bad.snap`.
- **Snapshot storage**: snapshots are stored base64-encoded under `localStorage` key `serum.state.snap` and never carry secret values.

## Verification status

Verified locally on macOS:
- `sh -n adapters/web/build-core.sh`
- `node --check` on every `src/*.js` module
- `node --test adapters/web/tests/conformance.test.mjs` (all golden frames, validation/tamper tests, redaction, `FieldSyncModel`, `Reconciler`/`RecoveryPolicy`, `EffectExecutor`, `WasmCoreSession`, and live WASM session test when `/tmp/serum-web-check/serum.wasm` is present)
- Static anti-slop scan via `antislop scan adapters/web`

Not yet verified in a live browser:
- Visual layout rendering and contrast checks across desktop, tablet (`600-1024px`), and mobile viewports
- Interactive Thai/CJK IME composition inside Chrome/Safari/Firefox
- Screen reader announcements (VoiceOver/NVDA/Orca) for `aria-live="assertive"`, `<dialog>`, and paginated listbox
- Live CORS `fetch()` behavior against remote HTTPS endpoints
