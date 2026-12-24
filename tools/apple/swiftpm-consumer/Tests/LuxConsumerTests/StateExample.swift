import LuxConsumer
import SwiftUI

struct PlaybackStatus: View {
    let state: LuxPlayerState

    var body: some View {
        HStack {
            Image(systemName: state.isPaused ? "pause.fill" : "play.fill")
            if state.duration.isFinite {
                ProgressView(value: min(state.currentTime, state.duration), total: state.duration)
            }
        }
    }
}
