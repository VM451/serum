# iOS and iPadOS adapter

The Swift package in `../macos` exports `SerumMobile`, a SwiftUI host that
uses `SerumKit` and the reference app's Blood C ABI. It targets iOS 26 and
iPadOS 26 or later and uses native controls and system Liquid Glass buttons.
The Xcode project in `SerumReference.xcodeproj` defines the `SerumReferenceIOS`
target and scheme so it does not collide with the macOS SwiftPM `SerumReference`
scheme.

Build the Blood library for an arm64 device and generate its C header:

```sh
mkdir -p adapters/macos/Vendor/ios adapters/macos/Sources/CSerum/include
blood build serum.reference.abi --target ios-arm64 --release --emit staticlib \
  --emit-header adapters/macos/Sources/CSerum/include/serum.h \
  -o adapters/macos/Vendor/ios/libserum.a
```

Cross-build the unsigned iOS application bundle with Xcode 27:

```sh
xcodebuild -project adapters/ios/SerumReference.xcodeproj \
  -scheme SerumReferenceIOS \
  -destination 'generic/platform=iOS' \
  CODE_SIGNING_ALLOWED=NO build
```

## Status

The unsigned `SerumReferenceIOS` target builds cleanly for `generic/platform=iOS`
with Xcode 27.3 (`27C47`) and SDK `iphoneos27.3`, linking Blood `libserum.a`,
`SerumKit`, and `SerumMobile`. Its processed `Info.plist` passes
`apple_ui_gate.py`.

## Open verification and gaps

- Physical-device installation requires configuring a `DEVELOPMENT_TEAM` for
  code signing on the paired iPad/iPhone hardware.
- Physical-device launch, VoiceOver, Dynamic Type, Reduce Transparency,
  Increase Contrast, Thai IME composition, and full component conformance have
  not been run.
- Bundled image assets and iPad `NavigationSplitView` layout still need to be
  added and verified on hardware.
- `SerumKit` error strings for missing registrations still mention `macos` by
  default when shared with iOS.
- Platform support remains experimental.
