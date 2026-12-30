# Android reference host

Experimental Android host pairing the Blood reference app, the portable C++17
protocol/codec/session code under `adapters/windows/src`, and Google Material 3
Views (`com.google.android.material:material:1.14.0`,
`androidx.appcompat:appcompat:1.8.0`, `androidx.core:core:1.20.0`). Targets
`arm64-v8a` on Android API 28 through API 37.

## Build configuration

- Android Gradle Plugin `9.3.2`, `compileSdk 37`, `targetSdk 37`, `minSdk 28`,
  Java 17 source/target compatibility.
- `gradle.properties` enables AndroidX (`android.useAndroidX=true`) with
  Jetifier disabled (`android.enableJetifier=false`).
- Dependencies in `app/build.gradle`:
  - `androidx.appcompat:appcompat:1.8.0`
  - `androidx.core:core:1.20.0`
  - `com.google.android.material:material:1.14.0`
- Google shifted MDC-Android Views `1.14.0` to maintenance mode in May 2026 in
  favor of Jetpack Compose Material 3. Migrating this host to Compose Material 3
  remains a future option.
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

## Material 3 UI mapping

- Theme & dynamic color: `Theme.Serum` extends
  `Theme.Material3.DayNight.NoActionBar` with light and dark semantic color
  tokens in `res/values/colors.xml`, `res/values/themes.xml`, and
  `res/values-night/themes.xml`. `MainActivity` applies
  `DynamicColors.applyToActivityIfAvailable(this)` before `setContentView`.
- Shell & chrome (`AppShell`, `MainActivity`): edge-to-edge layout
  (`EdgeToEdge.enable(this)` plus `ViewCompat.setOnApplyWindowInsetsListener`
  for system bars, display cutouts, and IME insets), `MaterialToolbar` with
  Back arrow when navigation depth > 1, promoted `toolbar` actions
  (`SHOW_AS_ACTION_IF_ROOM`), and `menu` overflow items
  (`SHOW_AS_ACTION_NEVER`), plus `OnBackPressedDispatcher` handling.
- Adaptive navigation (`NavigationViews`): `BottomNavigationView` on compact
  widths (< 600dp) and `NavigationRailView` on medium/expanded widths (>= 600dp)
  for up to 5 destinations, with a horizontal `MaterialButton` fallback row
  when a node supplies more than 5 items.
- Inputs (`InputViews`, `SerumEditText`): outlined `TextInputLayout` wrapping
  `SerumEditText` (subclass of `TextInputEditText` preserving IME composition
  safety and `FieldSync`), password toggle for `secureField`, `MaterialSwitch`
  for `toggle`, outlined exposed dropdown menu (`TextInputLayout` +
  non-editable `MaterialAutoCompleteTextView` with `NoFilterAdapter`) for
  `picker`, and flat selectable ripple list rows with `MaterialDivider` and
  outlined `MaterialButton` pagination controls.
- Modals (`ModalPresenter`): `MaterialAlertDialogBuilder` with role-aware
  buttons and `colorError` tinting for destructive actions, plus
  `BottomSheetDialog` with `BottomSheetDragHandleView`, `NestedScrollView`,
  and a `Close` text button. Programmatic dismiss suppresses `EVENT_DISMISS`.
- Display & feedback (`ViewRenderer`, `MainActivity`): `MaterialButton`
  variants (Filled primary, Tonal normal, Text quiet, Filled/Text destructive),
  Material 3 text appearance scale (`headlineMedium`, `titleLarge`,
  `titleMedium`, `bodyLarge`, `bodySmall`, monospace for `mono`),
  `LinearProgressIndicator` (determinate and indeterminate), non-interactive
  `Chip` for `reference.status`, `Snackbar` for attention notices and
  non-fatal errors, and an M3 error container banner on terminal trap failure.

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
- Keyed view reconciliation across `ViewStore`, `ViewRenderer`, `InputViews`,
  `NavigationViews`, `FieldSync`, and `SerumEditText` so live input focus and
  IME composing spans (including Thai tone/vowel sequences) are preserved.
- Mapping for all 21 v0 node kinds, `reference.status` custom view,
  `reference.attention` announcement, 48dp minimum touch targets, config-change
  lifecycle events, 2000ms dispatch watchdog logging, and trap recovery with
  bad-snapshot quarantine (`state.bad.snap`).

## Known gaps

- List rendering paginates the core-provided window rather than using a native
  virtualized scrolling container (`RecyclerView` / `ListView`).
- Desktop keyboard shortcuts (`shortcut` prop) are not wired to Android key
  events.
- `high_contrast` in `host_info` defaults to `false` (no public API 28 check).
- Runtime behavior, IME edge cases, dynamic-color contrast across wallpapers,
  16 KB page-size alignment of `libserum.so`, and Gradle/AGP 9.3.2 compilation
  remain unverified until built and run with the Android toolchain and a real
  device.
