import argparse
import pathlib
import re
import sys


ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/android"))

from cpp_inventory import installed_headers, public_declarations


PLAYER_HEADER = ROOT / "umbra/player/include/umbra/player/player.h"
EVENTS_HEADER = ROOT / "umbra/player/include/umbra/player/events.h"
ABI_HEADER = ROOT / "umbra/c_api/include/umbra/c_api/abi.h"
SWIFT_HEADER = ROOT / "tools/apple/swiftpm-consumer/Sources/LuxConsumer/LuxPlayer.swift"
PLAYER_BINDINGS = {
    "Create": ("LuxPlayer.init", "Bound through lux_player_create."),
    "~Player": ("LuxPlayer.deinit", "Bound through lux_player_destroy."),
    "Player(const Player&)": (None, "Excluded because Swift classes use reference semantics and do not clone player handles."),
    "operator=(const Player&)": (None, "Excluded because Swift classes use reference semantics and do not assign player handles."),
    "src": ("LuxPlayer.source", "Bound through the C ABI source getter."),
    "set_src": ("LuxPlayer.source", "Bound through the C ABI source setter."),
    "Load": ("LuxPlayer.load", "Bound. `load(_:)` also sets the source and returns once its metadata is loaded."),
    "CanPlayType": ("LuxPlayer.canPlayType", "Bound as LuxCanPlayTypeResult."),
    "network_state": ("LuxPlayer.networkState", "Bound."),
    "Play": ("LuxPlayer.play", "Bound as an async call that returns once playback starts and throws LuxPlayError when the request is rejected."),
    "Pause": ("LuxPlayer.pause", "Bound."),
    "paused": ("LuxPlayer.isPaused", "Bound."),
    "ended": ("LuxPlayer.hasEnded", "Bound."),
    "autoplay": ("LuxPlayer.autoplay", "Bound."),
    "set_autoplay": ("LuxPlayer.setAutoplay", "Bound."),
    "loop": ("LuxPlayer.loop", "Bound."),
    "set_loop": ("LuxPlayer.setLoop", "Bound."),
    "current_time": ("LuxPlayer.currentTime", "Bound."),
    "set_current_time": ("LuxPlayer.currentTime", "Bound."),
    "FastSeek": ("LuxPlayer.fastSeek", "Bound through the C ABI's configured snap mode."),
    "seeking": ("LuxPlayer.isSeeking", "Bound."),
    "duration": ("LuxPlayer.duration", "Bound."),
    "buffered": ("LuxPlayer.buffered", "Bound as an array of LuxTimeRange values."),
    "seekable": ("LuxPlayer.seekable", "Bound as an array of LuxTimeRange values."),
    "ready_state": ("LuxPlayer.readyState", "Bound."),
    "preload": ("LuxPlayer.preload", "Bound as LuxPreload."),
    "set_preload": ("LuxPlayer.setPreload", "Bound as LuxPreload."),
    "playback_rate": ("LuxPlayer.playbackRate", "Bound."),
    "set_playback_rate": ("LuxPlayer.playbackRate", "Bound."),
    "default_playback_rate": ("LuxPlayer.defaultPlaybackRate", "Bound."),
    "set_default_playback_rate": ("LuxPlayer.setDefaultPlaybackRate", "Bound."),
    "preserves_pitch": ("LuxPlayer.preservesPitch", "Bound."),
    "set_preserves_pitch": ("LuxPlayer.setPreservesPitch", "Bound."),
    "volume": ("LuxPlayer.volume", "Bound."),
    "set_volume": ("LuxPlayer.volume", "Bound."),
    "muted": ("LuxPlayer.isMuted", "Bound."),
    "set_muted": ("LuxPlayer.isMuted", "Bound."),
    "error": ("LuxPlayer.mediaError", "Bound as a Swift error value."),
    "text_tracks": ("LuxPlayer.textTracks", "Bound as an array of LuxTextTrack values without cues; setTextTrackMode(_:at:) changes a mode."),
    "AddTextTrack": (None, "Excluded because the Swift wrapper does not create text tracks."),
    "AddTextTrackFromUrl": (None, "Excluded because the Swift wrapper does not create text tracks."),
    "RemoveTextTrack": (None, "Excluded because the Swift wrapper does not create text tracks."),
    "audio_tracks": ("LuxPlayer.audioTracks", "Bound as an array of LuxAudioTrack values."),
    "video_tracks": ("LuxPlayer.videoTracks", "Bound as an array of LuxVideoTrack values."),
    "SelectAudioTrack": ("LuxPlayer.selectAudioTrack", "Bound; the result is false when the player refuses the selection."),
    "SelectVideoTrack": ("LuxPlayer.selectVideoTrack", "Bound; the result is false when the player refuses the selection."),
    "ClearVideoTrackSelection": ("LuxPlayer.clearVideoTrackSelection", "Bound; the result is false when the player refuses."),
    "GetStartDate": ("LuxPlayer.startDate", "Bound as an optional Date that is absent without a wall-clock mapping."),
    "DateAt": ("LuxPlayer.date(at:)", "Bound as an optional Date that is absent without a wall-clock mapping."),
    "SeekToLive": ("LuxPlayer.seekToLive", "Bound; the result is false when the presentation is not live."),
    "is_at_live_edge": ("LuxPlayer.isAtLiveEdge", "Bound; false when the presentation is not live."),
    "live_latency": ("LuxPlayer.liveLatency", "Bound as an optional Double that is absent when the presentation is not live."),
    "target_latency": ("LuxPlayer.targetLatency", "Bound as an optional Double that is absent when the presentation is not live."),
    "content_time": ("LuxPlayer.contentTime", "Bound."),
    "SeekToContentTime": ("LuxPlayer.seekToContentTime", "Bound; the result is false when the player refuses the seek."),
    "SetStitchedAdBreaks": ("LuxPlayer.setStitchedAdBreaks", "Bound with LuxStitchedAdBreak values, including the skip control and restrictions."),
    "ad_breaks": ("LuxPlayer.adBreaks", "Bound as an array of LuxAdBreak values with the skip control and restrictions."),
    "current_ad_break": ("LuxPlayer.currentAdBreak", "Bound as an optional LuxAdBreak that is absent outside a break."),
    "current_ad_break_time": ("LuxPlayer.currentAdBreakTime", "Bound; NaN outside a break."),
    "SetServerGuidedAdBreaks": ("LuxPlayer.setServerGuidedAdBreaks", "Bound with LuxServerGuidedAdBreak values, including the resume offset, skip control and restrictions."),
    "SetClientSideAdBreaks": ("LuxPlayer.setClientSideAdBreaks", "Bound with LuxClientSideAdBreak values."),
    "ReportClientSideAdBreak": ("LuxPlayer.reportClientSideAdBreak", "Bound; the result is false for an unknown break or an invalid time."),
    "EndClientSideAdBreak": ("LuxPlayer.endClientSideAdBreak", "Bound."),
    "AddAdRestrictionListener": ("LuxPlayer.adRestrictions", "Bound as a main-actor AsyncStream of LuxAdRestriction values; refusals are collected while a stream is open."),
    "SkipAdBreak": ("LuxPlayer.skipAdBreak", "Bound; the result is false while the skip control is closed."),
    "CanSkipAdBreak": ("LuxPlayer.canSkipAdBreak", "Bound."),
    "AddTimedMetadataListener": ("LuxPlayer.timedMetadata", "Bound as an AsyncStream of LuxTimedMetadata values; the player collects items only while a stream is open."),
    "SetAdTimeMapping": (None, "Excluded because the Swift wrapper does not yet bind lux_player_set_ad_time_mapping."),
    "SetVideoOutput": ("LuxPlayer.setVideoOutput", "Bound with the CALayer that hosts the picture, or nil to detach."),
    "Statistics": ("LuxPlayer.statistics", "Bound as a LuxStatistics value."),
    "settings": ("LuxPlayer.setting/setSetting/setAppSetting/resetUserSetting", "Bound through the C ABI settings getters, setters and user reset."),
    "DispatchEvents": ("LuxPlayer.drainEvents", "Bound as main-actor event draining."),
    "AddEventListener": ("LuxPlayer.events", "Bound as a main-actor AsyncStream."),
}
EVENT_TYPES = [
    "LoadStartEvent", "ProgressEvent", "SuspendEvent", "AbortEvent", "ErrorEvent",
    "EmptiedEvent", "StalledEvent", "LoadedMetadataEvent", "LoadedDataEvent",
    "CanPlayEvent", "CanPlayThroughEvent", "PlayingEvent", "WaitingEvent",
    "SeekingEvent", "SeekedEvent", "EndedEvent", "DurationChangeEvent",
    "TimeUpdateEvent", "PlayEvent", "PauseEvent", "RateChangeEvent", "ResizeEvent",
    "VolumeChangeEvent", "WarningEvent", "LiveEdgeChangeEvent",
    "AudioTrackAddEvent", "AudioTrackRemoveEvent", "AudioTracksChangeEvent",
    "VideoTrackAddEvent", "VideoTrackRemoveEvent", "VideoTracksChangeEvent",
    "TextTrackAddEvent", "TextTrackRemoveEvent", "TextTracksChangeEvent",
    "KeyStatusChangeEvent", "DrmSessionUpdateEvent",
]
EXCLUDED_EVENT_TYPES = []
EXTRA_PUBLIC_TYPES = {
    "Player": "Bound as LuxPlayer.",
    "PlayerOptions": "Excluded because the C ABI owns task-runner configuration and does not accept C++ callbacks.",
    "FastSeekSnap": "Excluded because the C ABI does not expose a fast-seek snap configuration.",
    "NetworkState": "Bound as the numeric LuxPlayer.networkState value.",
    "ReadyState": "Bound as the numeric LuxPlayer.readyState value.",
    "Preload": "Bound as LuxPreload.",
    "MediaErrorCode": "Bound as LuxMediaError.code.",
    "MediaError": "Bound as LuxMediaError; catalogue detail fields are absent from the current C ABI.",
    "PlayResultCode": "Excluded because play completion results are not exposed by the current C ABI.",
    "PlayResult": "Excluded because the current C ABI discards the C++ Play callback result.",
    "PlayCallback": "Excluded because callback completion values are not exposed by the current C ABI.",
    "ElementState": "Excluded because the C ABI event payload contains only sequence, current time and duration.",
    "EventType": "Bound as LuxEvent cases.",
    "Subscription": "Excluded because Swift AsyncStream owns event observation lifetime.",
    "CanPlayTypeResult": "Bound as LuxCanPlayTypeResult.",
    "TimeRange": "Bound as LuxTimeRange.",
    "TimeRanges": "Bound as arrays of LuxTimeRange values.",
    "TextTrackKind": "Bound as LuxTextTrackKind.",
    "TextTrackMode": "Bound as LuxTextTrackMode.",
    "TextTrackListEventType": "Bound as the text-track LuxEvent cases.",
    "StyledTextRun": "Excluded because the Swift wrapper does not expose cues.",
    "TextEmphasis": "Excluded because the Swift wrapper does not expose cues.",
    "TextEmphasisPosition": "Excluded because the Swift wrapper does not expose cues.",
    "TextEmphasisStyle": "Excluded because the Swift wrapper does not expose cues.",
    "TextEmphasisSymbol": "Excluded because the Swift wrapper does not expose cues.",
    "TextCue": "Excluded because the Swift wrapper does not expose cues.",
    "BitmapCue": "Excluded because the Swift wrapper does not expose cues.",
    "TextTrack": "Bound as LuxTextTrack value snapshots; cues are not exposed.",
    "TextTrackList": "Bound as an array of LuxTextTrack values.",
    "MetricStability": "Excluded because the C ABI carries no stability marker; unstable values are grouped as LuxStatistics.unstableDebug.",
    "Statistic": "Bound as optional values.",
    "UnstableDebugStatistics": "Bound as LuxDebugStatistics with the members the C ABI carries: display, caps, playback path and audio underruns.",
    "StatisticsSnapshot": "Bound as LuxStatistics.",
    "AdBreakInfo": "Bound as LuxAdBreak snapshots.",
    "AdRestriction": "Bound as LuxAdRestriction values emitted by LuxPlayer.adRestrictions.",
    "AdRestrictionKind": "Bound as LuxAdRestrictionKind.",
    "AdTimeMapping": "Excluded because the Swift wrapper does not expose the ad-time mapping contract.",
    "AssCuePlacement": "Excluded because the Swift wrapper does not expose text cues.",
    "AudioTrack": "Bound as LuxAudioTrack values.",
    "AudioTrackKind": "Bound as LuxMediaTrackKind for audio tracks.",
    "ClientSideAdBreak": "Bound as LuxClientSideAdBreak.",
    "CueRegionMode": "Excluded because the Swift wrapper does not expose text cues.",
    "DrmSessionInfo": "Excluded because Swift LuxEvent cases omit the DRM session detail carried by the C ABI.",
    "KeyStatus": "Excluded because Swift LuxEvent cases omit the key statuses carried by the C ABI.",
    "KeyStatusEntry": "Excluded because Swift LuxEvent cases omit the key status entries carried by the C ABI.",
    "KeyStatusName": "Excluded because the C++ enum-name helper is not exposed by the C ABI.",
    "LogLevel": "Excluded because the C ABI does not expose C++ log records or sinks.",
    "LogRecord": "Excluded because the C ABI does not expose C++ log records or sinks.",
    "LogSink": "Excluded because the C ABI does not accept C++ log callbacks.",
    "MediaErrorCodeFor": "Excluded because the C++ error-code helper is not exposed by the C ABI.",
    "PlaybackPathKind": "Bound as LuxPlaybackPath.",
    "PlaybackPathReason": "Bound as LuxPlaybackPathReason.",
    "RenditionCapReason": "Bound as LuxRenditionCapReason.",
    "ServerGuidedAdBreak": "Bound as LuxServerGuidedAdBreak.",
    "SettingValue": "Bound through LuxSettingKey<Value> and the LuxPlayer setting accessors.",
    "Settings": "Bound as the generated LuxSettings keys and LuxPlayer setting accessors.",
    "SharedBitmapCue": "Excluded because the Swift wrapper does not expose text cues.",
    "StitchedAdBreak": "Bound as LuxStitchedAdBreak.",
    "TimedMetadata": "Bound as LuxTimedMetadata values emitted by LuxPlayer.timedMetadata.",
    "TimedMetadataKind": "Bound as LuxTimedMetadataKind.",
    "TraceCategory": "Excluded because the C ABI does not expose C++ trace records or sinks.",
    "TracePhase": "Excluded because the C ABI does not expose C++ trace records or sinks.",
    "TraceRecord": "Excluded because the C ABI does not expose C++ trace records or sinks.",
    "TraceSink": "Excluded because the C ABI does not accept C++ trace callbacks.",
    "VideoCodecFamily": "Bound as LuxVideoCodecFamily.",
    "VideoDynamicRange": "Bound as LuxVideoDynamicRange.",
    "VideoOutputResult": "Excluded because LuxPlayer.setVideoOutput reports C ABI status as LuxError instead of exposing this C++ result.",
    "VideoTrack": "Bound as LuxVideoTrack values.",
    "VideoTrackKind": "Bound as LuxMediaTrackKind for video tracks.",
    "kMaxPendingTimedMetadata": "Excluded because it is an internal timed-metadata queue limit.",
}


def declarations(header):
    content = header.read_text(encoding="utf-8")
    if header == PLAYER_HEADER:
        content = content.split(" public:", 1)[-1].split(" private:", 1)[0]
    return set(re.findall(
        r"\b(?:void|bool|char|short|int|long|float|double|size_t|"
        r"u?int(?:8|16|32|64)_t|std::\w+(?:<[^;{}]+>)?|[A-Z]\w+)"
        r"(?:\s*[*&][\s*&]*|\s+)(\w+)\s*\(", content))


def player_public_declarations():
    names = set()
    for path, header in installed_headers(ROOT):
        if not path.startswith("umbra/player/"):
            continue
        names.update(
            declaration.rsplit("::", 1)[-1]
            for declaration in public_declarations(header)
            if declaration.startswith("umbra::player::")
            and declaration.count("::") == 2
        )
    return names


def report():
    player_declarations = declarations(PLAYER_HEADER)
    missing = sorted(player_declarations - set(PLAYER_BINDINGS) - {"Create", "Player"})
    if missing:
        raise RuntimeError("Unclassified Player declarations: " + ", ".join(missing))
    unparsed = {"~Player", "Player(const Player&)", "operator=(const Player&)"}
    stale = sorted(set(PLAYER_BINDINGS) - player_declarations - unparsed)
    if stale:
        raise RuntimeError("Stale Player classifications: " + ", ".join(stale))
    public_declarations = player_public_declarations()
    classified_declarations = (
        set(EXTRA_PUBLIC_TYPES) | set(EVENT_TYPES) | set(EXCLUDED_EVENT_TYPES)
    )
    missing_public = sorted(public_declarations - classified_declarations)
    if missing_public:
        raise RuntimeError(
            "Unclassified installed Player declarations: "
            + ", ".join(missing_public)
        )
    stale_public = sorted(classified_declarations - public_declarations)
    if stale_public:
        raise RuntimeError(
            "Stale public type classifications: " + ", ".join(stale_public)
        )
    event_declarations = set(re.findall(r"struct (\w+Event)\s*\{", EVENTS_HEADER.read_text(encoding="utf-8")))
    if event_declarations != set(EVENT_TYPES) | set(EXCLUDED_EVENT_TYPES):
        raise RuntimeError("Event type inventory differs from events.h")
    abi = ABI_HEADER.read_text(encoding="utf-8")
    swift = SWIFT_HEADER.read_text(encoding="utf-8")
    abi_events = set(re.findall(r"LUX_EVENT_\w+", abi))
    swift_events = set(re.findall(r"LUX_EVENT_\w+", swift))
    if abi_events != swift_events:
        raise RuntimeError("C ABI and Swift event inventories differ")
    if "umbra::" in swift or "std::" in swift or '#include "umbra/' in swift:
        raise RuntimeError("Swift SDK declarations must not expose C++ types")
    lines = [
        "# Swift binding coverage",
        "",
        "Generated by `tools/apple/swift_coverage.py` from the installed C++ player headers.",
        "",
        "## Player declarations",
        "",
        "| C++ declaration | Swift surface | Status | Reason |",
        "|---|---|---|---|",
    ]
    for name in sorted(PLAYER_BINDINGS):
        surface, reason = PLAYER_BINDINGS[name]
        status = "Bound" if surface else "Excluded"
        surface_text = surface if surface else "—"
        lines.append(f"| `Player::{name}` | {surface_text} | {status} | {reason} |")
    lines.extend(["", "## Events", "", "| C++ event | Swift surface | Status |", "|---|---|---|"])
    for event in EVENT_TYPES:
        lines.append(f"| `{event}` | `LuxEvent` case | Bound |")
    for event in EXCLUDED_EVENT_TYPES:
        lines.append(f"| `{event}` | — | Excluded |")
    lines.extend([
        "",
        "Track list events are bound without the track identifier, and DRM session events without the key system,",
        "session and key statuses, which the C ABI delivers only as entry detail through",
        "`lux_player_poll_entry_with_detail`.",
        "Each `events` stream receives subsequent events independently. Cancelling one stream does not cancel",
        "others. `close()` finishes all streams and releases the player; streams created after close finish",
        "immediately. Destruction also finishes streams. Player operations are confined to the main actor.",
    ])
    lines.extend(["", "## Public types and declarations", "", "| C++ declaration | Status | Reason |", "|---|---|---|"])
    for name, reason in sorted(EXTRA_PUBLIC_TYPES.items()):
        status = "Bound" if reason.startswith("Bound") else "Excluded"
        lines.append(f"| `{name}` | {status} | {reason} |")
    lines.extend([
        "",
        "Event payload members other than sequence, current time and duration are excluded because the current C",
        "event struct does not carry them. This includes `ErrorEvent.error` and `WarningEvent.detail`.",
    ])
    lines.extend([
        "",
        "## Settings and Penumbra factory",
        "",
        "Settings get and set are bound through `lux_settings_get` and `lux_settings_set`. The app layer and the user reset",
        "are bound through `lux_settings_set_app` and `lux_settings_reset_user`. `LuxSettings`, generated from the",
        "settings schema, adds a typed key for each setting that applies to iOS, iPadOS or tvOS.",
        "`lux_player_create` uses the linked Penumbra default-port factory. The Apple XCFramework links",
        "`libpenumbra_apple_port.a`, so Swift needs no separate port registration entry point. The wrapper",
        "reports unsupported operations through `LuxError.unsupported`.",
        "",
    ])
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    arguments = parser.parse_args()
    result = report()
    if arguments.check:
        if arguments.check.read_text(encoding="utf-8") != result:
            raise SystemExit("Swift binding coverage report is stale")
    elif arguments.output:
        arguments.output.write_text(result, encoding="utf-8")
    else:
        sys.stdout.write(result)


if __name__ == "__main__":
    main()
