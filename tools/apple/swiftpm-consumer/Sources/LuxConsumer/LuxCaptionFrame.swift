import Foundation
import Lux

package struct LuxCaptionFrameInfo: Equatable, Sendable {
    package let version: UInt64
    package let showing: Int
}

extension LuxPlayer {
    package var textTrackCount: Int {
        get throws {
            var count = 0
            try Self.check(lux_player_text_track_count(rawHandle, &count))
            return count
        }
    }

    package var hasShowingCaptionTrack: Bool {
        get throws {
            for index in 0..<(try textTrackCount) {
                var track: lux_track_handle = 0
                try Self.check(lux_player_text_track_at(rawHandle, index, &track))
                defer { _ = lux_text_track_release(track) }
                var kind: UInt32 = 0
                var mode: UInt32 = 0
                try Self.check(lux_text_track_get_kind(track, &kind))
                try Self.check(lux_text_track_get_mode(track, &mode))
                let captions =
                    kind == UInt32(LUX_TEXT_TRACK_CAPTIONS) || kind == UInt32(LUX_TEXT_TRACK_SUBTITLES)
                if captions, mode == UInt32(LUX_TEXT_TRACK_SHOWING) {
                    return true
                }
            }
            return false
        }
    }

    package func takeCaptionFrame() throws -> LuxCaptionFrameInfo {
        var frame = lux_caption_frame()
        frame.struct_size = UInt32(MemoryLayout<lux_caption_frame>.size)
        try Self.check(lux_player_take_caption_frame(rawHandle, &frame))
        return LuxCaptionFrameInfo(version: frame.version, showing: Int(frame.showing))
    }

    package func readCaptionFrame() throws -> Data {
        var size = 0
        let first = lux_player_read_caption_frame(rawHandle, nil, &size)
        if first != LUX_STATUS_BUFFER_TOO_SMALL {
            try Self.check(first)
        }
        var bytes = [CChar](repeating: 0, count: size)
        try Self.check(lux_player_read_caption_frame(rawHandle, &bytes, &size))
        return Data(bytes.prefix(size).map { UInt8(bitPattern: $0) })
    }
}
