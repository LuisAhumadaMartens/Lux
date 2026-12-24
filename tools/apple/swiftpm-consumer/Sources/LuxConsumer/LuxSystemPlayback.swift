package struct LuxPlaybackSnapshot: Equatable, Sendable {
    package var currentTime: Double
    package var duration: Double
    package var playbackRate: Double
    package var playing: Bool
    package var advancing: Bool
    package var seekable: ClosedRange<Double>?
    package var inAdBreak: Bool

    package init(
        currentTime: Double = 0,
        duration: Double = .nan,
        playbackRate: Double = 1,
        playing: Bool = false,
        advancing: Bool = false,
        seekable: ClosedRange<Double>? = nil,
        inAdBreak: Bool = false
    ) {
        self.currentTime = currentTime
        self.duration = duration
        self.playbackRate = playbackRate
        self.playing = playing
        self.advancing = advancing
        self.seekable = seekable
        self.inAdBreak = inAdBreak
    }

    package var isLive: Bool { duration == .infinity }

    package var knownDuration: Double? {
        duration.isFinite && duration > 0 ? duration : nil
    }

    package var canSeek: Bool { seekable != nil && !inAdBreak }

    package func seekTarget(_ position: Double) -> Double? {
        guard canSeek, position.isFinite, let seekable else { return nil }
        return min(max(position, seekable.lowerBound), seekable.upperBound)
    }
}

@MainActor
package protocol LuxSystemTransport: AnyObject {
    func snapshot() -> LuxPlaybackSnapshot?
    func play()
    func pause()
    func seek(to position: Double)
}

@MainActor
package final class LuxPlayerTransport: LuxSystemTransport {
    private weak var player: LuxPlayer?

    package init(player: LuxPlayer) {
        self.player = player
    }

    package func snapshot() -> LuxPlaybackSnapshot? {
        guard let player,
              let readyState = try? player.readyState, readyState >= 1,
              (try? player.mediaError()) == nil,
              let currentTime = try? player.currentTime,
              let duration = try? player.duration,
              let playbackRate = try? player.playbackRate,
              let paused = try? player.isPaused,
              let ended = try? player.hasEnded,
              let seeking = try? player.isSeeking else {
            return nil
        }
        let playing = !paused && !ended
        let ranges = (try? player.seekable) ?? []
        var seekable: ClosedRange<Double>?
        if let start = ranges.first?.start, let end = ranges.last?.end, end > start {
            seekable = start...end
        }
        return LuxPlaybackSnapshot(
            currentTime: currentTime,
            duration: duration,
            playbackRate: playbackRate,
            playing: playing,
            advancing: playing && !seeking && readyState >= 3,
            seekable: seekable,
            inAdBreak: (try? player.currentAdBreak) != nil
        )
    }

    package func play() {
        guard let player else { return }
        Task { try? await player.play() }
    }

    package func pause() {
        try? player?.pause()
    }

    package func seek(to position: Double) {
        try? player?.setCurrentTime(position)
    }
}
