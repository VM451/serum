// swift-tools-version: 5.9
import PackageDescription
import Foundation

let pkgDir = URL(fileURLWithPath: #filePath).deletingLastPathComponent().path
let linkFlags: [LinkerSetting] = [
    .unsafeFlags(["-L\(pkgDir)/Vendor"], .when(platforms: [.macOS])),
    .unsafeFlags(["-L\(pkgDir)/Vendor/ios"], .when(platforms: [.iOS])),
    .linkedLibrary("serum"),
]

let package = Package(
    name: "Serum",
    platforms: [.macOS(.v14), .iOS("26.0")],
    products: [
        .library(name: "SerumKit", targets: ["SerumKit"]),
        .library(name: "SerumMobile", targets: ["SerumMobile"]),
        .executable(name: "SerumReference", targets: ["SerumReference"]),
        .executable(name: "SerumInspect", targets: ["SerumInspect"]),
    ],
    targets: [
        .target(
            name: "CSerum",
            path: "Sources/CSerum",
            publicHeadersPath: "include"
        ),
        .target(
            name: "SerumKit",
            dependencies: ["CSerum"],
            path: "Sources/SerumKit",
            linkerSettings: linkFlags
        ),
        .target(
            name: "SerumMobile",
            dependencies: ["SerumKit"],
            path: "Sources/SerumMobile",
            linkerSettings: linkFlags
        ),
        .executableTarget(
            name: "SerumReference",
            dependencies: ["SerumKit", "CSerum"],
            path: "Sources/SerumReference",
            linkerSettings: linkFlags
        ),
        .executableTarget(
            name: "SerumInspect",
            dependencies: ["SerumKit", "CSerum"],
            path: "Sources/SerumInspect",
            linkerSettings: linkFlags
        ),
        .testTarget(
            name: "SerumKitTests",
            dependencies: ["SerumKit", "CSerum"],
            path: "Tests/SerumKitTests",
            linkerSettings: linkFlags
        ),
    ]
)
