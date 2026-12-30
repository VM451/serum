# Serum Linux adapter

This GTK 4 host consumes the shared Serum frame protocol through the portable
C++ session, codec, field sync, reconciler, and recovery modules alongside the
Blood C ABI. It has NOT been compiled or run on Linux with GTK 4, libsoup 3,
libsecret, or CMake yet.

## Implemented behavior

- Window chrome: `GtkHeaderBar` hosts top-level `toolbar` buttons and `menu`
  actions (via `GMenu` and `GSimpleAction`).
- Controls: text with semantic GTK classes, buttons with role and emphasis
  classes plus shortcut tooltips, persistent `GtkEntry` and `GtkPasswordEntry`
  wired to `FieldSyncModel` and `GtkEditable` delegate `preedit-changed` hooks,
  check button toggles, labeled `GtkDropDown` pickers, navigation selector with
  Back button, `GtkListBox` rows, spacers, directional `GtkScrolledWindow`,
  `GtkImage`, determinate and pulsing indeterminate `GtkProgressBar`,
  `GtkAlertDialog` modals, transient modal `GtkWindow` sheets, and the
  `reference.status` custom view. Unsupported custom views fail explicitly.
- Large lists: lists above 200 rows expose `Previous rows` and `Next rows`
  paging controls. Scroll-driven virtualization with `GtkListView` remains to
  be implemented.
- Effects: `http.request` runs asynchronously via libsoup 3 (`HTTPS` only,
  `GET`/`POST`/`PUT`/`PATCH`/`DELETE`, redirects disabled, 16 MiB body cap,
  timeout and screen-scope cancellation). `secret.get`, `secret.set`, and
  `secret.delete` use libsecret async Secret Service calls. `storage.get`,
  `storage.set`, and `storage.remove` use a private `GKeyFile` (`storage.ini`,
  mode `0600`). `reference.attention` triggers `gtk_widget_error_bell`.
- Lifecycle and recovery: stale frames are rejected via `Reconciler`. Core
  traps destroy the wedged instance and run `RecoveryPolicy` (up to 4 attempts,
  saving `state.bad.snap` if restore fails and starting clean).

## Dependencies

- Blood 0.0.28
- Clang 16+ (or GCC 11+)
- CMake 3.20+
- pkg-config
- GTK 4.10+ development headers (`gtk4`)
- libsoup 3.0 development headers (`libsoup-3.0`)
- libsecret 1 development headers (`libsecret-1`)
- A Secret Service provider at runtime (such as GNOME Keyring or KeePassXC)
  for `secret.*` effects

## Build and run on Linux

From the repository root:

```sh
mkdir -p build/linux/include/serum
blood build serum.reference.abi --release --emit staticlib --emit-header build/linux/include/serum/serum.h -o build/linux/libserum.a
cmake -S adapters/linux -B build/linux-gtk
cmake --build build/linux-gtk --parallel 2
./build/linux-gtk/serum-reference
```

Snapshots are loaded from `$XDG_DATA_HOME/serum/state.srsnap` (or the GLib
user data directory) and replaced atomically on shutdown.

## Unverified items requiring Linux

Compilation, linking, GTK 4 widget rendering on Wayland and X11, real IME
composition, libsoup TLS verification, Secret Service behavior, keyboard and
screen-reader accessibility, trap recovery, large-list scroll virtualization,
memory usage, performance, and desktop packaging still need Linux testing.
