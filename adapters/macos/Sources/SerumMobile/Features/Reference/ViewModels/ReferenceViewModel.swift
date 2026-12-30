#if os(iOS)
import Foundation
import Observation
import SerumKit
import UIKit

@Observable
@MainActor
final class ReferenceViewModel {
    let core: AppModel

    init() throws {
        let host = HostInfo(
            platform: UIDevice.current.userInterfaceIdiom == .pad ? "ipados" : "ios",
            locale: Locale.current.identifier,
            appearance: UITraitCollection.current.userInterfaceStyle == .dark ? "dark" : "light",
            reduceMotion: UIAccessibility.isReduceMotionEnabled,
            highContrast: UIAccessibility.isDarkerSystemColorsEnabled
        )
        core = AppModel(
            host: host,
            registry: try makePlatformRegistry(),
            customViews: ["reference.status"],
            snapshotStore: FileSnapshotStore.defaultStore()
        )
    }
}
#endif
