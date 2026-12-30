import SwiftUI
import SerumMobile

@main
struct SerumReferenceApp: App {
    var body: some Scene {
        WindowGroup {
            ReferenceContent()
        }
    }
}

private struct ReferenceContent: View {
    private let content: Result<SerumMobileView, Error>

    init() {
        content = Result { try SerumMobileView() }
    }

    var body: some View {
        switch content {
        case .success(let view):
            view
        case .failure(let error):
            ContentUnavailableView(
                "Unable to start",
                systemImage: "exclamationmark.triangle",
                description: Text(error.localizedDescription)
            )
        }
    }
}
