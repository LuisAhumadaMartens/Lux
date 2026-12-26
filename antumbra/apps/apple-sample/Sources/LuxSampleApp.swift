import SwiftUI

@main
struct LuxSampleApp: App {
    @State private var settings = SettingsStore(options: LaunchOptions.current)
    @State private var log = PlaybackLog()

    var body: some Scene {
        WindowGroup {
            CatalogueScreen(options: .current, settings: settings, log: log)
        }
    }
}
