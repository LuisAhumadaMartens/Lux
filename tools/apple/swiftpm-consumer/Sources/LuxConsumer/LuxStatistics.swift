import Lux

public enum LuxRenditionCapReason: Sendable, Equatable {
    case display
    case decode
    case setting
    case unknown(UInt32)

    init(rawValue: UInt32) {
        switch rawValue {
        case UInt32(LUX_RENDITION_CAP_REASON_DISPLAY): self = .display
        case UInt32(LUX_RENDITION_CAP_REASON_DECODE): self = .decode
        case UInt32(LUX_RENDITION_CAP_REASON_SETTING): self = .setting
        default: self = .unknown(rawValue)
        }
    }
}

public enum LuxPlaybackPath: Sendable, Equatable {
    case pipeline
    case urlPlayer
    case unknown(UInt32)

    init(rawValue: UInt32) {
        switch rawValue {
        case UInt32(LUX_PLAYBACK_PATH_PIPELINE): self = .pipeline
        case UInt32(LUX_PLAYBACK_PATH_URL_PLAYER): self = .urlPlayer
        default: self = .unknown(rawValue)
        }
    }
}

public enum LuxPlaybackPathReason: Sendable, Equatable {
    case `default`
    case requested
    case externalPlayback
    case interstitials
    case noURLPlayer
    case unsupportedSource
    case unknown(UInt32)

    init(rawValue: UInt32) {
        switch rawValue {
        case UInt32(LUX_PLAYBACK_PATH_REASON_DEFAULT): self = .default
        case UInt32(LUX_PLAYBACK_PATH_REASON_REQUESTED): self = .requested
        case UInt32(LUX_PLAYBACK_PATH_REASON_EXTERNAL_PLAYBACK): self = .externalPlayback
        case UInt32(LUX_PLAYBACK_PATH_REASON_INTERSTITIALS): self = .interstitials
        case UInt32(LUX_PLAYBACK_PATH_REASON_NO_URL_PLAYER): self = .noURLPlayer
        case UInt32(LUX_PLAYBACK_PATH_REASON_UNSUPPORTED_SOURCE): self = .unsupportedSource
        default: self = .unknown(rawValue)
        }
    }
}

public struct LuxDebugStatistics: Sendable, Equatable {
    public let displayWidth: UInt32?
    public let displayHeight: UInt32?
    public let overloadHeight: UInt32?
    public let renditionCapHeight: UInt32?
    public let renditionCapReason: LuxRenditionCapReason?
    public let playbackPath: LuxPlaybackPath?
    public let playbackPathReason: LuxPlaybackPathReason?
    public let audioUnderruns: UInt64?
}

public struct LuxStatistics: Sendable, Equatable {
    public let averageInitialStartupTime: Double?
    public let startupFailures: UInt64?
    public let playbackFailurePercentage: Double?
    public let averagePlaybackStalledCount: Double?
    public let averageStalledTimePercentage: Double?
    public let averagePlaybackBitrateKilobitsPerSecond: Double?
    public let averageSegmentBitrateBitsPerSecond: Double?
    public let renditionSwitchCount: UInt64?
    public let droppedFrames: UInt64?
    public let liveLatencyMilliseconds: Double?
    public let unstableDebug: LuxDebugStatistics
}

extension LuxPlayer {
    public var statistics: LuxStatistics {
        get throws {
            var record = lux_statistics()
            record.struct_size = UInt32(MemoryLayout<lux_statistics>.size)
            try Self.check(lux_player_get_statistics(rawHandle, &record))
            func present<Value>(_ index: Int32, _ value: Value) -> Value? {
                record.present_mask & (1 << UInt64(index)) == 0 ? nil : value
            }
            let debug = LuxDebugStatistics(
                displayWidth: present(LUX_STATISTIC_DISPLAY_WIDTH, record.display_width),
                displayHeight: present(LUX_STATISTIC_DISPLAY_HEIGHT, record.display_height),
                overloadHeight: present(LUX_STATISTIC_OVERLOAD_HEIGHT, record.overload_height),
                renditionCapHeight: present(LUX_STATISTIC_RENDITION_CAP_HEIGHT, record.rendition_cap_height),
                renditionCapReason: present(LUX_STATISTIC_RENDITION_CAP_REASON, LuxRenditionCapReason(rawValue: record.rendition_cap_reason)),
                playbackPath: present(LUX_STATISTIC_PLAYBACK_PATH, LuxPlaybackPath(rawValue: record.playback_path)),
                playbackPathReason: present(LUX_STATISTIC_PLAYBACK_PATH_REASON, LuxPlaybackPathReason(rawValue: record.playback_path_reason)),
                audioUnderruns: present(LUX_STATISTIC_AUDIO_UNDERRUNS, record.audio_underruns)
            )
            return LuxStatistics(
                averageInitialStartupTime: present(LUX_STATISTIC_AVERAGE_INITIAL_STARTUP_TIME, record.average_initial_startup_time_s),
                startupFailures: present(LUX_STATISTIC_STARTUP_FAILURES, record.startup_failures),
                playbackFailurePercentage: present(LUX_STATISTIC_PLAYBACK_FAILURE_PERCENTAGE, record.playback_failure_percentage),
                averagePlaybackStalledCount: present(LUX_STATISTIC_AVERAGE_PLAYBACK_STALLED_COUNT, record.average_playback_stalled_count),
                averageStalledTimePercentage: present(LUX_STATISTIC_AVERAGE_STALLED_TIME_PERCENTAGE, record.average_stalled_time_percentage),
                averagePlaybackBitrateKilobitsPerSecond: present(LUX_STATISTIC_AVERAGE_PLAYBACK_BITRATE, record.average_playback_bitrate_kbps),
                averageSegmentBitrateBitsPerSecond: present(LUX_STATISTIC_AVERAGE_SEGMENT_BITRATE, record.average_segment_bitrate_bps),
                renditionSwitchCount: present(LUX_STATISTIC_RENDITION_SWITCH_COUNT, record.rendition_switch_count),
                droppedFrames: present(LUX_STATISTIC_DROPPED_FRAMES, record.dropped_frames),
                liveLatencyMilliseconds: present(LUX_STATISTIC_LIVE_LATENCY, record.live_latency_ms),
                unstableDebug: debug
            )
        }
    }
}
