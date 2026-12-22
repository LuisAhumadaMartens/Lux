import LuxConsumer
import LuxPlayerUI
import SwiftUI

@main
struct RemoteHost: App {
    private let player: LuxPlayer
    private let model: LuxUIModel
    @State private var exited = false

    init() {
        do {
            let player = try LuxPlayer()
            try player.setSetting("60000", for: "ui.controls.auto_hide_ms")
            self.player = player
            let ui = try LuxUI(player: player, layout: .tv)
            model = LuxUIModel(ui: ui, messages: LuxUIMessages(locale: Locale(identifier: "en")))
            model.send(.showControls)
            model.send(.focusChrome)
        } catch {
            fatalError("Cannot initialise the player: \(error)")
        }
    }

    var body: some Scene {
        WindowGroup {
            if exited {
                Text("Player closed")
                    .accessibilityIdentifier("host.closed")
            } else {
                LuxPlayerControls(model: model, remote: LuxRemoteController(model: model, player: player))
                    .task { [exit = $exited] in
                        model.effectHandler = { effect in
                            if effect == .backToApp {
                                exit.wrappedValue = true
                            }
                        }
                    }
            }
        }
    }
}
