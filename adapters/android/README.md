# Android reference host

Experimental Android host pairing the Blood reference app, the portable C++17
protocol/codec/session code under `adapters/windows/src`, and native Android
framework views (`android.widget.*`, no AndroidX dependencies). Targets
`arm64-v8a` on Android API 28 through API 37.

## Build configuration

- Android Gradle Plugin `9.3.2`, `compileSdk 37`, `targetSdk 37`, `minSdk 28`,
  Java 17 source/target compatibility.
- No Gradle wrapper (`gradlew`) is checked in. Build with a local Gradle
  installation, JDK 17+, Android SDK 37, and Android NDK (`ANDROID_NDK_HOME`).
- `build-core.sh` invokes `blood build serum.reference.abi --release --emit cdylib`
  targeting `BLOOD_TARGET` (default `android-arm64`) and writes `libserum.so` to
  `app/src/main/jniLibs/arm64-v8a/` and `serum.h` to
  `app/src/main/cpp/include/serum/serum.h`.
- Blood `0.0.28` documents `android-arm64` in `docs/targets.md`; its
  `blood guide ffi` output excludes Android only on the `--emit staticlib` line.
  Building `libserum.so` locally still requires an Android NDK toolchain and
  remains unverified on this machine.

## Verification status

NOT built, compiled, linked, or tested with Android SDK, Android NDK, Gradle,
or an Android device. This host machine does not have a Java runtime, `jni.h`
for Android, Gradle, or an Android SDK/NDK installed.

## Implemented in source

- Direct frame JSON serialization in `bridge.cpp` preserving unredacted
  `secret.set` payloads for `AndroidKeyStore`, plus UTF-8 byte-array JNI
  transport and `CoreTrapException` propagation with `"for platform android"`
  error rewriting.
- Protocol tags 1 through 12 mapped strictly in `NativeCore` and `bridge.cpp`,
  with typed entry points for toggle changes, lifecycle extras
  (`appearance`, `locale`), effect results, and HTTP results.
- `Effects` with separate storage/secret and HTTP daemon executors, duplicate
  `request_id` suppression, per-request timeouts, scope cancellation,
  off-main-thread `HttpURLConnection.disconnect()`, HTTPS-only non-redirecting
  requests, and `AndroidKeyStore` AES-256-GCM encryption in `SecretStore`.
- Keyed view reconciliation in `ViewRenderer` paired with `FieldSync` and
  `SerumEditText` so live `EditText` focus and IME composing spans (including
  Thai tone/vowel sequences) are preserved across frames.
- Mapping for all 21 v0 node kinds, `reference.status` custom view,
  `reference.attention` announcement, semantic text styles, 48dp minimum touch
  targets, `labelFor` input accessibility, hardware/gesture Back navigation,
  config-change lifecycle events, 2000ms dispatch watchdog logging, and trap
  recovery with bad-snapshot quarantine (`state.bad.snap`).

## Known gaps

- List rendering paginates the core-provided window rather than using a native
  virtualized scrolling container (`RecyclerView` / `ListView`).
- Desktop keyboard shortcuts (`shortcut` prop) are not wired to Android key
  events.
- `high_contrast` in `host_info` defaults to `false` (no public API 28 check).
- Runtime behavior, IME edge cases, 16 KB page-size alignment of `libserum.so`,
  and Gradle/AGP 9.3.2 compilation remain unverified until built and run with
  the Android toolchain and a real device.
