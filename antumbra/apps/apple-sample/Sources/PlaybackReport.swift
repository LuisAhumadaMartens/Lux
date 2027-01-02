import Foundation
import LuxConsumer

struct PlaybackReport: Codable, Equatable {
    enum State: String, Codable {
        case loading, paused, playing, ended, failed
    }

    var stream: String
    var sessionID = UUID()
    var state = State.loading
    var readyState: UInt32 = 0
    var position = 0.0
    var seeking = false
    var scrubPreview: Bool?
    var scrubPreviewCount: Int?
    var lastScrubPreviewPosition: Double?
    var duration = 0.0
    var volume = 1.0
    var muted = false
    var audio = ""
    var captions = ""
    var video = false
    var usesSampleBuffers = false
    var error = ""

    @MainActor
    mutating func read(_ player: LuxPlayer) {
        readyState = (try? player.readyState) ?? 0
        seeking = (try? player.isSeeking) ?? seeking
        position = (try? player.currentTime) ?? position
        let length = (try? player.duration) ?? 0
        duration = length.isFinite ? length : 0
        volume = (try? player.volume) ?? volume
        muted = (try? player.isMuted) ?? muted
        audio = (try? player.audioTracks)?.first(where: \.isEnabled)?.language ?? ""
        captions = (try? player.textTracks)?.first(where: { $0.mode == .showing })?.language ?? ""
        video = (try? player.videoTracks)?.contains(where: \.isSelected) ?? false
        if let failure = try? player.mediaError() {
            error = "\(failure.code): \(failure.message)"
        }
        if !error.isEmpty {
            state = .failed
        } else if readyState == 0 {
            state = .loading
        } else if (try? player.hasEnded) == true {
            state = .ended
        } else {
            state = (try? player.isPaused) == false ? .playing : .paused
        }
    }

    var json: String {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.sortedKeys]
        guard let data = try? encoder.encode(self) else { return "{}" }
        return String(decoding: data, as: UTF8.self)
    }

    func save() {
        guard let directory = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first else {
            return
        }
        try? Data(json.utf8).write(to: directory.appendingPathComponent("lux-result.json"), options: .atomic)
    }
}
