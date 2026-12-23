import Foundation
import Observation

@MainActor
@Observable
public final class LuxPlayerState {
    public private(set) var source = ""
    public private(set) var networkState: UInt32 = 0
    public private(set) var readyState: UInt32 = 0
    public private(set) var mediaError: LuxMediaError?
    public private(set) var currentTime = 0.0
    public private(set) var duration = Double.nan
    public private(set) var startDate: Date?
    public private(set) var isPaused = true
    public private(set) var hasEnded = false
    public private(set) var isSeeking = false
    public private(set) var buffered: [LuxTimeRange] = []
    public private(set) var seekable: [LuxTimeRange] = []
    public private(set) var autoplay = false
    public private(set) var loop = false
    public private(set) var preload = LuxPreload.auto
    public private(set) var volume = 1.0
    public private(set) var isMuted = false
    public private(set) var playbackRate = 1.0
    public private(set) var defaultPlaybackRate = 1.0
    public private(set) var preservesPitch = true
    public private(set) var isAtLiveEdge = false
    public private(set) var liveLatency: Double?
    public private(set) var targetLatency: Double?
    public private(set) var audioTracks: [LuxAudioTrack] = []
    public private(set) var videoTracks: [LuxVideoTrack] = []
    public private(set) var textTracks: [LuxTextTrack] = []
    public private(set) var contentTime = 0.0
    public private(set) var adBreaks: [LuxAdBreak] = []
    public private(set) var currentAdBreak: LuxAdBreak?
    public private(set) var currentAdBreakTime = Double.nan
    public private(set) var canSkipAdBreak = false

    init() {}

    func refresh(from player: LuxPlayer?) {
        set(\.source) { try player?.source ?? "" }
        set(\.networkState) { try player?.networkState ?? 0 }
        set(\.readyState) { try player?.readyState ?? 0 }
        set(\.mediaError) { try player?.mediaError() }
        set(\.duration) { try player?.duration ?? .nan }
        set(\.currentTime) { try player?.currentTime ?? 0 }
        set(\.startDate) { try player?.startDate }
        set(\.isPaused) { try player?.isPaused ?? true }
        set(\.hasEnded) { try player?.hasEnded ?? false }
        set(\.isSeeking) { try player?.isSeeking ?? false }
        set(\.buffered) { try player?.buffered ?? [] }
        set(\.seekable) { try player?.seekable ?? [] }
        set(\.autoplay) { try player?.autoplay ?? false }
        set(\.loop) { try player?.loop ?? false }
        set(\.preload) { try player?.preload ?? .auto }
        set(\.volume) { try player?.volume ?? 1 }
        set(\.isMuted) { try player?.isMuted ?? false }
        set(\.playbackRate) { try player?.playbackRate ?? 1 }
        set(\.defaultPlaybackRate) { try player?.defaultPlaybackRate ?? 1 }
        set(\.preservesPitch) { try player?.preservesPitch ?? true }
        set(\.isAtLiveEdge) { try player?.isAtLiveEdge ?? false }
        set(\.liveLatency) { try player?.liveLatency }
        set(\.targetLatency) { try player?.targetLatency }
        set(\.audioTracks) { try player?.audioTracks ?? [] }
        set(\.videoTracks) { try player?.videoTracks ?? [] }
        set(\.textTracks) { try player?.textTracks ?? [] }
        set(\.contentTime) { try player?.contentTime ?? 0 }
        set(\.adBreaks) { try player?.adBreaks ?? [] }
        set(\.currentAdBreak) { try player?.currentAdBreak }
        set(\.currentAdBreakTime) { try player?.currentAdBreakTime ?? .nan }
        set(\.canSkipAdBreak) { try player?.canSkipAdBreak ?? false }
    }

    private func set<Value: Equatable>(
        _ keyPath: ReferenceWritableKeyPath<LuxPlayerState, Value>,
        _ read: () throws -> Value
    ) {
        do {
            let value = try read()
            if value != self[keyPath: keyPath] {
                self[keyPath: keyPath] = value
            }
        } catch {
            return
        }
    }

    private func set(
        _ keyPath: ReferenceWritableKeyPath<LuxPlayerState, Double>,
        _ read: () throws -> Double
    ) {
        do {
            let value = try read()
            let previous = self[keyPath: keyPath]
            if value != previous && !(value.isNaN && previous.isNaN) {
                self[keyPath: keyPath] = value
            }
        } catch {
            return
        }
    }
}
