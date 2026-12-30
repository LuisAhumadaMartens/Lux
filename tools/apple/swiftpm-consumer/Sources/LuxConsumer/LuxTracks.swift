import Lux

public enum LuxMediaTrackKind: Sendable, Equatable {
    case main
    case alternative
    case descriptions
    case commentary
    case dub
    case sign
    case emergency
    case captions
    case subtitles
    case metadata
    case unknown(UInt32)

    static func audio(_ rawValue: UInt32) -> LuxMediaTrackKind {
        switch rawValue {
        case UInt32(LUX_AUDIO_TRACK_MAIN): .main
        case UInt32(LUX_AUDIO_TRACK_ALTERNATIVE): .alternative
        case UInt32(LUX_AUDIO_TRACK_DESCRIPTIONS): .descriptions
        case UInt32(LUX_AUDIO_TRACK_COMMENTARY): .commentary
        case UInt32(LUX_AUDIO_TRACK_DUB): .dub
        case UInt32(LUX_AUDIO_TRACK_SIGN): .sign
        case UInt32(LUX_AUDIO_TRACK_EMERGENCY): .emergency
        case UInt32(LUX_AUDIO_TRACK_CAPTIONS): .captions
        case UInt32(LUX_AUDIO_TRACK_SUBTITLES): .subtitles
        case UInt32(LUX_AUDIO_TRACK_METADATA): .metadata
        default: .unknown(rawValue)
        }
    }

    static func video(_ rawValue: UInt32) -> LuxMediaTrackKind {
        switch rawValue {
        case UInt32(LUX_VIDEO_TRACK_MAIN): .main
        case UInt32(LUX_VIDEO_TRACK_ALTERNATIVE): .alternative
        case UInt32(LUX_VIDEO_TRACK_DESCRIPTIONS): .descriptions
        case UInt32(LUX_VIDEO_TRACK_COMMENTARY): .commentary
        case UInt32(LUX_VIDEO_TRACK_SIGN): .sign
        case UInt32(LUX_VIDEO_TRACK_EMERGENCY): .emergency
        case UInt32(LUX_VIDEO_TRACK_CAPTIONS): .captions
        case UInt32(LUX_VIDEO_TRACK_SUBTITLES): .subtitles
        case UInt32(LUX_VIDEO_TRACK_METADATA): .metadata
        default: .unknown(rawValue)
        }
    }
}

public struct LuxAudioTrack: Sendable, Equatable, Identifiable {
    public let id: String
    public let kind: LuxMediaTrackKind
    public let label: String
    public let language: String
    public let isEnabled: Bool
}

public enum LuxVideoCodecFamily: Sendable, Equatable {
    case unknown
    case h264
    case hevc
    case av1
    case vp9
    case vp8
    case theora

    init(rawValue: UInt32) {
        switch rawValue {
        case UInt32(LUX_VIDEO_CODEC_H264): self = .h264
        case UInt32(LUX_VIDEO_CODEC_HEVC): self = .hevc
        case UInt32(LUX_VIDEO_CODEC_AV1): self = .av1
        case UInt32(LUX_VIDEO_CODEC_VP9): self = .vp9
        case UInt32(LUX_VIDEO_CODEC_VP8): self = .vp8
        case UInt32(LUX_VIDEO_CODEC_THEORA): self = .theora
        default: self = .unknown
        }
    }
}

public enum LuxVideoDynamicRange: Sendable, Equatable {
    case sdr
    case pq
    case hlg
    case dolbyVision

    init(rawValue: UInt32) {
        switch rawValue {
        case UInt32(LUX_VIDEO_RANGE_PQ): self = .pq
        case UInt32(LUX_VIDEO_RANGE_HLG): self = .hlg
        case UInt32(LUX_VIDEO_RANGE_DOLBY_VISION): self = .dolbyVision
        default: self = .sdr
        }
    }
}

public struct LuxVideoTrack: Sendable, Equatable, Identifiable {
    public let id: String
    public let kind: LuxMediaTrackKind
    public let label: String
    public let language: String
    public let isSelected: Bool
    public let height: Int
    public let bitrateBitsPerSecond: Int64
    public let codec: String
    public let width: Int
    public let codecFamily: LuxVideoCodecFamily
    public let frameRate: Double
    public let dynamicRange: LuxVideoDynamicRange
    public let isPlayable: Bool
}

public enum LuxTextTrackKind: Sendable, Equatable {
    case subtitles
    case captions
    case descriptions
    case chapters
    case metadata
    case unknown(UInt32)

    init(rawValue: UInt32) {
        switch rawValue {
        case UInt32(LUX_TEXT_TRACK_SUBTITLES): self = .subtitles
        case UInt32(LUX_TEXT_TRACK_CAPTIONS): self = .captions
        case UInt32(LUX_TEXT_TRACK_DESCRIPTIONS): self = .descriptions
        case UInt32(LUX_TEXT_TRACK_CHAPTERS): self = .chapters
        case UInt32(LUX_TEXT_TRACK_METADATA): self = .metadata
        default: self = .unknown(rawValue)
        }
    }
}

public enum LuxTextTrackMode: Sendable, Equatable {
    case disabled
    case hidden
    case showing
    case unknown(UInt32)

    init(rawValue: UInt32) {
        switch rawValue {
        case UInt32(LUX_TEXT_TRACK_DISABLED): self = .disabled
        case UInt32(LUX_TEXT_TRACK_HIDDEN): self = .hidden
        case UInt32(LUX_TEXT_TRACK_SHOWING): self = .showing
        default: self = .unknown(rawValue)
        }
    }

    var rawValue: UInt32 {
        switch self {
        case .disabled: UInt32(LUX_TEXT_TRACK_DISABLED)
        case .hidden: UInt32(LUX_TEXT_TRACK_HIDDEN)
        case .showing: UInt32(LUX_TEXT_TRACK_SHOWING)
        case .unknown(let value): value
        }
    }
}

public struct LuxTextTrack: Sendable, Equatable {
    public let id: String
    public let kind: LuxTextTrackKind
    public let label: String
    public let language: String
    public let mode: LuxTextTrackMode
}

extension LuxPlayer {
    public var audioTracks: [LuxAudioTrack] {
        get throws {
            var count = 0
            try Self.check(lux_player_audio_track_count(rawHandle, &count))
            return try (0..<count).map { index in
                var record = lux_audio_track()
                record.struct_size = UInt32(MemoryLayout<lux_audio_track>.size)
                let bytes = try Self.packedStrings { strings, size in
                    lux_player_audio_track_at(rawHandle, index, &record, strings, size)
                }
                let strings = Self.unpack(bytes, sizes: [record.id_size, record.label_size, record.language_size])
                return LuxAudioTrack(
                    id: strings[0],
                    kind: .audio(record.kind),
                    label: strings[1],
                    language: strings[2],
                    isEnabled: record.enabled != 0
                )
            }
        }
    }

    public var videoTracks: [LuxVideoTrack] {
        get throws {
            var count = 0
            try Self.check(lux_player_video_track_count(rawHandle, &count))
            return try (0..<count).map { index in
                var record = lux_video_track()
                record.struct_size = UInt32(MemoryLayout<lux_video_track>.size)
                let bytes = try Self.packedStrings { strings, size in
                    lux_player_video_track_at(rawHandle, index, &record, strings, size)
                }
                let sizes = [record.id_size, record.label_size, record.language_size, record.codec_size]
                let strings = Self.unpack(bytes, sizes: sizes)
                return LuxVideoTrack(
                    id: strings[0],
                    kind: .video(record.kind),
                    label: strings[1],
                    language: strings[2],
                    isSelected: record.selected != 0,
                    height: Int(record.height),
                    bitrateBitsPerSecond: record.bitrate_bps,
                    codec: strings[3],
                    width: Int(record.width),
                    codecFamily: LuxVideoCodecFamily(rawValue: record.codec_family),
                    frameRate: record.frame_rate,
                    dynamicRange: LuxVideoDynamicRange(rawValue: record.dynamic_range),
                    isPlayable: record.playable != 0
                )
            }
        }
    }

    public var textTracks: [LuxTextTrack] {
        get throws {
            var count = 0
            try Self.check(lux_player_text_track_count(rawHandle, &count))
            return try (0..<count).map { index in
                try withTextTrack(at: index) { track in
                    var kind: UInt32 = 0
                    var mode: UInt32 = 0
                    try Self.check(lux_text_track_get_kind(track, &kind))
                    try Self.check(lux_text_track_get_mode(track, &mode))
                    return LuxTextTrack(
                        id: try Self.string { lux_text_track_get_id(track, $0, $1) },
                        kind: LuxTextTrackKind(rawValue: kind),
                        label: try Self.string { lux_text_track_get_label(track, $0, $1) },
                        language: try Self.string { lux_text_track_get_language(track, $0, $1) },
                        mode: LuxTextTrackMode(rawValue: mode)
                    )
                }
            }
        }
    }

    public func setTextTrackMode(_ mode: LuxTextTrackMode, at index: Int) throws {
        guard index >= 0 else { throw LuxError.invalidArgument }
        try withTextTrack(at: index) { track in
            try Self.check(lux_text_track_set_mode(track, mode.rawValue))
        }
        refreshState()
    }

    public func selectAudioTrack(_ id: String) throws -> Bool {
        var selected: UInt8 = 0
        try id.utf8CString.withUnsafeBufferPointer { bytes in
            try Self.check(lux_player_select_audio_track(rawHandle, bytes.baseAddress, bytes.count - 1, &selected))
        }
        refreshState()
        return selected != 0
    }

    public func selectVideoTrack(_ id: String) throws -> Bool {
        var selected: UInt8 = 0
        try id.utf8CString.withUnsafeBufferPointer { bytes in
            try Self.check(lux_player_select_video_track(rawHandle, bytes.baseAddress, bytes.count - 1, &selected))
        }
        refreshState()
        return selected != 0
    }

    public func clearVideoTrackSelection() throws -> Bool {
        var cleared: UInt8 = 0
        try Self.check(lux_player_clear_video_track_selection(rawHandle, &cleared))
        refreshState()
        return cleared != 0
    }

    private func withTextTrack<Value>(at index: Int, _ body: (lux_track_handle) throws -> Value) throws -> Value {
        var track: lux_track_handle = 0
        try Self.check(lux_player_text_track_at(rawHandle, index, &track))
        defer { _ = lux_text_track_release(track) }
        return try body(track)
    }

    private static func packedStrings(
        _ read: (UnsafeMutablePointer<CChar>?, UnsafeMutablePointer<Int>) -> lux_status
    ) throws -> [CChar] {
        var size = 0
        let first = read(nil, &size)
        if first != LUX_STATUS_OK && first != LUX_STATUS_BUFFER_TOO_SMALL {
            try check(first)
        }
        var bytes = [CChar](repeating: 0, count: size)
        try bytes.withUnsafeMutableBufferPointer { buffer in
            try check(read(buffer.baseAddress, &size))
        }
        return bytes
    }

    private static func string(
        _ read: (UnsafeMutablePointer<CChar>?, UnsafeMutablePointer<Int>) -> lux_status
    ) throws -> String {
        String(decoding: try packedStrings(read).map { UInt8(bitPattern: $0) }, as: UTF8.self)
    }

    private static func unpack(_ bytes: [CChar], sizes: [UInt32]) -> [String] {
        var offset = 0
        return sizes.map { size in
            let end = offset + Int(size)
            defer { offset = end }
            return String(decoding: bytes[offset..<end].map { UInt8(bitPattern: $0) }, as: UTF8.self)
        }
    }
}
