# Accessibility and IME

Status: implementation hooks are in place and covered by unit/conformance
tests where they are logic. **No on-screen accessibility or real-IME pass was
run.** The checklist at the end is the open manual work. Do not mark these
items done until someone runs them on real hardware.

## What the protocol and core guarantee

- Every interactive node must have a non-empty accessible name: `label`
  (buttons, toggle, picker, text fields, list, navigation), `text` (text),
  `alt` (image), `title` (dialog), `accessibility_label` (custom views). The
  core validator and both host validators reject a node with a blank name.
- Text styles are semantic tokens (`title`, `subtitle`, `headline`, `caption`,
  `mono`, `body`); no raw font names, sizes or colours are allowed through the
  protocol. Hosts map tokens to system styles.
- Button `role` (`normal`, `primary`, `destructive`) and `emphasis` map to
  native button styles; hosts may add native destructive colouring.
- The progress bar carries its label; dialog actions are real native buttons.
- Custom view `reference.status` exposes one combined accessibility label
  (`label: detail`) built from `accessibility_label`, with its decorative dot
  hidden from accessibility.
- Windowed lists (10,000 rows) render only visible rows + overscan as native
  controls; row selection is by stable key, so assistive technology never sees
  10,000 hidden cells at once.

## macOS host (SwiftUI + AppKit)

| Item | Implementation |
|---|---|
| Text | `Text` with semantic font, selection enabled, `accessibilityLabel` = text |
| Button | Native `Button`, `.accessibilityLabel(label)`, disabled state from `enabled`, optional keyboard shortcut (`CmdOrCtrl` → Command) |
| Text field / secure field | AppKit `NSTextField` / `NSSecureTextField`; label attached with `setAccessibilityLabel`; visible caption hidden from accessibility (`accessibilityHidden`) so VoiceOver reads the field name once |
| Toggle | Native `Toggle(label, isOn:)`, `.accessibilityLabel(label)` |
| Picker | Menu-style `Picker`, visible label hidden from accessibility, `.accessibilityLabel(label)` |
| List | AppKit `NSTableView` with `.accessibilityLabel(label)`; selection changes are announced natively; row count = core count |
| Navigation | `NavigationSplitView`; sidebar `List` has `.accessibilityLabel("Sections")`, items use label text |
| Dialog | SwiftUI `.alert` with native action buttons (destructive role when `role == "destructive"`); sheet with title and Close button |
| Status / banner | Combined accessibility element with the notification text; busy overlay labelled "Serum core is busy" |
| Startup error | Error text selectable and labelled with the full message |
| Light/dark | System semantic colours throughout (`Color`, `.secondary`, material backgrounds); `appearance` is sent to the core and respects the system colour scheme |
| Keyboard | Native focus order; shortcuts from `shortcut` props; dialogs keyboard-operable via system alert; list arrow-key selection via NSTableView; `Esc`/Return handled by native controls |
| Reduce motion | Host info flag `reduce_motion` is sent to the core; the reference UI uses almost no custom animation, so the system setting has little to suppress. The Dock attention effect is not motion. |
| High contrast | Host info flag `high_contrast` is sent; UI relies on system semantic colours/materials which respond to Increase Contrast |
| Text scaling | Host info `text_scale` (50–300%) is sent to the core state; **the reference SwiftUI renderer does not explicitly scale fonts by `text_scale`** — it uses fixed semantic sizes. This is a known gap for an explicit in-app text scale setting. |

### IME handling on macOS

`NativeTextFieldView` (both plain and secure fields):

1. `controlTextDidChange`: if the field editor `hasMarkedText()` (composition
   in progress), the coordinator calls `fieldBeganComposition(nodeId)` and
   records the host text locally; **no `change` event is sent while marked
   text is active**.
2. When marked text ends (commit or cancel), the next callback calls
   `fieldEndedComposition(nodeId, finalText:)`:
   - if final text differs from the last synced text → send `change` with the
     next host revision;
   - otherwise → adopt any deferred core text silently (no event).
3. `controlTextDidEndEditing` commits a still-active composition.
4. `updateNSView` never replaces `stringValue` while composing; it only adopts
   the model's text when the field is not composing and differs.
5. Core frames during composition are deferred by `FieldSyncModel` and applied
   at composition end if no commit change superseded them.
6. Stale echoes (`core revision <= host revision`) are ignored, so typing is
   never overwritten by an old frame.

Unit tests cover the state machine with Thai, Japanese, Chinese and emoji
samples (`FieldSyncTests`, portable `test_field_sync`). Real IME behaviour with
the system input methods was not tested on screen.

### Windows host (unverified)

- Accessible names are set with `AutomationProperties::SetName` on TextBlock,
  Button, TextBox, PasswordBox, CheckBox, ComboBox, ListView, ScrollViewer,
  Image, ProgressBar, navigation list and the status badge.
- Text fields reuse the same `FieldSyncModel` logic; plain `TextBox` handles
  `TextCompositionStarted` / `TextCompositionEnded` and `TextChanged`
  (ignored while composing). `PasswordBox` has no composition events, so the
  IME guard is not wired there; secure fields are never overwritten by core
  text because the core sends no text for them.
- High contrast, text scaling and reduce motion rely on WinUI system theme
  resources; host info flags are sent but not separately applied.

## Manual checklist (OPEN — run on real hardware)

Mark each row Pass/Fail with date and OS version. None of these were run in
this checkout.

### VoiceOver (macOS)

- [ ] Start app, press `Cmd+F5`; VoiceOver reads the window title and the
      first control with its name (not "button").
- [ ] Tab through Form: Name field ("Name"), Notify toggle, Save button,
      Clear button; each is announced once with its label and role/value.
- [ ] Type in Name; VoiceOver echoes characters; no duplicate announcements
      from hidden captions.
- [ ] Rows screen: sidebar sections announced as "Sections"; selecting a row
      announces its label and selected state; scrolling keeps focus order.
- [ ] Open Delete dialog: alert title, message and both buttons announced;
      destructive button has the right role; Escape cancels and sends dismiss.
- [ ] Trigger Debug › Simulate Core Trap: recovery notification is announced.
- [ ] Status badge is announced as one item, e.g. "Sync status: Saved".

### Keyboard only (macOS)

- [ ] All controls reachable with Tab / Shift-Tab; no keyboard trap.
- [ ] `Cmd+S` saves, `Cmd+R`? (only shortcuts declared by the core apply),
      Enter in a text field submits, Escape closes dialogs.
- [ ] Windowed list: Up/Down changes selection, Page Up/Down and Home/End
      scroll and load new windows without jumping.

### IME (macOS, on-screen)

- [ ] Japanese (Hiragana → Kanji conversion): type, convert, commit; no frame
      replaces the marked text mid-composition; committed text reaches the
      core and survives a snapshot/relaunch.
- [ ] Chinese (Pinyin): same.
- [ ] Korean (Hangul): same, including composition cancel (Esc).
- [ ] Thai: multi-character combining marks stay intact; core echo does not
      split them.
- [ ] Vietnamese (Telex): tone marks compose correctly.
- [ ] Cancel composition (Esc): field shows the pre-composition text and no
      change is sent.
- [ ] A core-driven overwrite arriving during composition is deferred and
      applied at commit (or dropped if the user's commit wins) — use Lab's
      programmatic set-text button if present, or the debug inspector.
- [ ] Secure field: IME input works and the token is never shown in the
      inspector JSON or logs.

### System settings (macOS)

- [ ] Dark mode: all screens readable; text, borders, banners and dialog
      surfaces adapt.
- [ ] Increase Contrast: controls remain visible.
- [ ] Reduce Motion: no unwanted animation.
- [ ] Larger text / display scaling: layout does not clip labels or buttons
      at 1280×800 and at the default window size.
- [ ] Long translated strings (Thai locale): buttons and rows grow, text
      truncates or wraps without overlap.

### Windows (Narrator, keyboard, IME, high contrast) — after the WinUI host builds

- [ ] Narrator reads labels for all controls on Form, Rows, Network, Lab.
- [ ] Tab order and keyboard activation; `Ctrl+S` saves.
- [ ] IME in TextBox for Japanese/Chinese/Korean/Thai/Vietnamese.
- [ ] Dark mode / high contrast / text scaling (Windows settings).
- [ ] Secure field is announced as password and its content is never visible
      to automation.

## Known gaps to fix before claiming full accessibility sign-off

1. No on-screen verification at all (largest gap).
2. `text_scale` from host info is not applied to SwiftUI text sizes in the
   reference renderer; an in-app text size control is not exposed.
3. Windows `PasswordBox` lacks IME composition events; confirm IME works there
   or wrap with a custom secure text control.
4. Windowed NSTableView cell reuse should be checked with VoiceOver on a
   flicked 10,000-row list.
