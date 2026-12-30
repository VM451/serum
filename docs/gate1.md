# Gate 1 — 3-way comparison (Serum vs plain SwiftUI vs SwiftCrossUI)

Question: is Serum's abstraction worth its overhead compared with writing a
small app directly in SwiftUI, or with SwiftCrossUI (a cross-platform SwiftUI
style framework)?

## Result: PARTIAL — only the plain SwiftUI baseline and the Serum reference
## build were measured. The SwiftCrossUI comparison was NOT run.

## What was run

Reference machine: Apple M2, 8 GB RAM, macOS 27.0.1, Swift 6.4.4, Blood
0.0.28 (see `docs/perf.md`).

### Plain SwiftUI baseline (35 lines)

A single-file app with a two-column `NavigationSplitView` (3 sections), a
profile form (title, text field, toggle, save button with counter) and a
50-row `List`. Built with:

```sh
swiftc -parse-as-library -O main.swift -o Gate1SwiftUI
```

| Metric | Result |
|---|---|
| Source lines | 35 |
| Compile + link time (wall) | 1.20 s |
| Binary size | 103,136 bytes |

Source kept outside the repo at `/tmp/gate1/swiftui/main.swift` on the build
machine. The app was built, not opened for visual review.

### Serum reference app (this repository)

| Metric | Result |
|---|---|
| Declarative app logic (Blood: `examples/reference/src`, state/update/view) | 1,265 lines total incl. tests; core `core/src` 2,261 lines |
| Core + ABI + app static library (`libserum.a`, release) | 1,014,968 bytes |
| macOS Swift host (`SerumKit` + `SerumReference` sources) | ~3,700 lines (package total incl. tests 5,113 lines) |
| Clean release build of the Swift app | ~6–10 s (`serum build`, incremental release builds observed 6–10 s) |
| App bundle size | 1,689,753 bytes (ad-hoc signed `.app`, release binary 1,686,624 bytes) |
| N1 p95 dispatch + encode on 221-node screen | 1.27 ms (Swift debug tests), 0.29 ms (C++ adapter) |

The Serum side is not an apples-to-apples "same small app" measurement: the
reference app includes 21 component kinds, a 10,000-row windowed list, HTTP,
storage, secrets, dialogs, recovery, snapshots, a debug inspector and 8
conformance scenarios. The minimal SwiftUI app is only the form/nav/list
slice of the same idea without any of those guarantees.

### SwiftCrossUI comparison — NOT RUN

Reasons, recorded honestly:

- SwiftCrossUI requires fetching external Swift packages and backend
  toolkits (Gtk/AppKit backends) that are not vendored in this offline build
  environment.
- No measurement of SwiftCrossUI compile time, binary size, typing latency or
  scroll behaviour was taken; no comparison numbers are claimed.

## Interpretation (directional only)

- A plain SwiftUI screen is much smaller in code and binary than a full Serum
  host + core; that is the expected cost of a cross-platform,
  protocol-isolated, conformance-tested framework with its own state machine
  in Blood.
- Serum's per-dispatch cost (p95 1.27 ms debug / 0.29 ms O1 on a 221-node
  screen) is within its N1 budget, so the structure is affordable for the
  reference screens.
- The gate cannot be declared fully passed until the SwiftCrossUI comparison
  runs and on-screen interaction numbers exist (see `docs/perf.md`).

## Reproducing

```sh
mkdir -p /tmp/gate1/swiftui && cd /tmp/gate1/swiftui
# write the 35-line main.swift shown in this repo's history (or recreate it
# from the description above), then:
time swiftc -parse-as-library -O main.swift -o Gate1SwiftUI
ls -l Gate1SwiftUI
```

For the Serum side: `./tools/serum build`, then `./tools/serum test` and
`./tools/serum perf`.
