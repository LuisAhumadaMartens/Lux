import argparse
import json
import pathlib
import re
import sys


ROOT = pathlib.Path(__file__).resolve().parents[2]
PLAYER_HEADER = ROOT / "umbra/player/include/umbra/player/player.h"
TEXT_TRACK_HEADER = ROOT / "umbra/player/include/umbra/player/text_track.h"
EVENTS_HEADER = ROOT / "umbra/player/include/umbra/player/events.h"
C_API_HEADER = ROOT / "umbra/c_api/include/umbra/c_api/c_api.h"
WEB_CMAKE = ROOT / "web/CMakeLists.txt"
BINDINGS = ROOT / "web/bindings.json"
DECLARATIONS = ROOT / "web/lux.d.ts"

PLAYER_BINDINGS = {
    "Create": (["static create"], "Bound through lux_player_create; dispose() releases the handle."),
    "src": (["get src", "getSource"], "Bound."),
    "set_src": (["set src", "setSource"], "Bound."),
    "Load": (["load"], "Bound."),
    "CanPlayType": (["canPlayType"], "Bound; returns the HTML media strings."),
    "network_state": (["get networkState", "getNetworkState"], "Bound."),
    "Play": (["play"], "Bound; the promise settles from the play result."),
    "Pause": (["pause"], "Bound."),
    "paused": (["get paused", "isPaused"], "Bound."),
    "ended": (["get ended", "hasEnded"], "Bound."),
    "autoplay": (["get autoplay", "getAutoplay"], "Bound."),
    "set_autoplay": (["set autoplay", "setAutoplay"], "Bound."),
    "loop": (["get loop", "getLoop"], "Bound."),
    "set_loop": (["set loop", "setLoop"], "Bound."),
    "current_time": (["get currentTime", "getCurrentTime"], "Bound."),
    "set_current_time": (["set currentTime", "setCurrentTime"], "Bound."),
    "FastSeek": (["fastSeek"], "Bound."),
    "seeking": (["get seeking", "isSeeking"], "Bound."),
    "duration": (["get duration", "getDuration"], "Bound."),
    "buffered": (["get buffered", "getBuffered"], "Bound as an array of LuxTimeRange values."),
    "seekable": (["get seekable", "getSeekable"], "Bound as an array of LuxTimeRange values."),
    "ready_state": (["get readyState", "getReadyState"], "Bound."),
    "preload": (["get preload", "getPreload"], "Bound."),
    "set_preload": (["set preload", "setPreload"], "Bound."),
    "playback_rate": (["get playbackRate", "getPlaybackRate"], "Bound."),
    "set_playback_rate": (["set playbackRate", "setPlaybackRate"], "Bound."),
    "default_playback_rate": (["get defaultPlaybackRate", "getDefaultPlaybackRate"], "Bound."),
    "set_default_playback_rate": (["set defaultPlaybackRate", "setDefaultPlaybackRate"], "Bound."),
    "preserves_pitch": (["get preservesPitch", "getPreservesPitch"], "Bound."),
    "set_preserves_pitch": (["set preservesPitch", "setPreservesPitch"], "Bound."),
    "volume": (["get volume", "getVolume"], "Bound."),
    "set_volume": (["set volume", "setVolume"], "Bound."),
    "muted": (["get muted", "isMuted"], "Bound."),
    "set_muted": (["set muted", "setMuted"], "Bound."),
    "error": (["get error", "getError"], "Bound as LuxMediaError with the catalogue detail."),
    "text_tracks": (["getTextTracks"], "Bound as LuxTextTrack objects that own their handles."),
    "AddTextTrack": (["addTextTrack"], "Bound."),
    "AddTextTrackFromUrl": (["addTextTrackFromUrl"], "Bound."),
    "RemoveTextTrack": (["removeTextTrack"], "Bound."),
    "audio_tracks": (["get audioTracks", "getAudioTracks"], "Bound as LuxAudioTrack snapshots."),
    "video_tracks": (["get videoTracks", "getVideoTracks"], "Bound as LuxVideoTrack snapshots."),
    "SelectAudioTrack": (["selectAudioTrack"], "Bound."),
    "SelectVideoTrack": (["selectVideoTrack"], "Bound."),
    "ClearVideoTrackSelection": (["clearVideoTrackSelection"], "Bound."),
    "GetStartDate": (["getStartDate"], "Bound as a Date that is invalid without a wall-clock mapping."),
    "DateAt": (["dateAt"], "Bound as a Date that is invalid without a wall-clock mapping."),
    "SeekToLive": (["seekToLive"], "Bound."),
    "is_at_live_edge": (["get isAtLiveEdge"], "Bound."),
    "live_latency": (["get liveLatency"], "Bound; NaN when the presentation is not live."),
    "target_latency": (["get targetLatency"], "Bound; NaN when the presentation is not live."),
    "content_time": (["get contentTime"], "Bound."),
    "SeekToContentTime": (["seekToContentTime"], "Bound."),
    "SetStitchedAdBreaks": (["setStitchedAdBreaks"], "Bound."),
    "ad_breaks": (["get adBreaks", "getAdBreaks"], "Bound as LuxAdBreak snapshots."),
    "current_ad_break": (["get currentAdBreak", "getCurrentAdBreak"], "Bound; null outside a break."),
    "current_ad_break_time": (["get currentAdBreakTime"], "Bound; NaN outside a break."),
    "SetServerGuidedAdBreaks": (["setServerGuidedAdBreaks"], "Bound."),
    "SetClientSideAdBreaks": (["setClientSideAdBreaks"], "Bound."),
    "ReportClientSideAdBreak": (["reportClientSideAdBreak"], "Bound."),
    "EndClientSideAdBreak": (["endClientSideAdBreak"], "Bound."),
    "SetAdTimeMapping": (["setAdTimeMapping"], "Bound; the methods of the JavaScript mapping answer through the Wasm function table."),
    "AddAdRestrictionListener": (["setAdRestrictionListener"], "Bound as one listener that runs after each drain of the event queue."),
    "SkipAdBreak": (["skipAdBreak"], "Bound."),
    "CanSkipAdBreak": (["canSkipAdBreak"], "Bound."),
    "AddTimedMetadataListener": (["setTimedMetadataListener"], "Bound as one listener that runs after each drain of the event queue."),
    "Statistics": (["getStatistics"], "Bound as a LuxStatistics snapshot."),
    "settings": (["getSetting", "setSetting", "setAppSetting", "resetUserSetting"], "Bound through the C ABI settings getters, setters and user reset."),
    "DispatchEvents": ([], "Bound as the drain that the player schedules on the JavaScript event loop when the engine notifies it."),
    "AddEventListener": ([], "Bound as EventTarget.addEventListener with the event names of LuxPlayerEventMap."),
    "SetVideoOutput": (None, "Not applicable because it takes a native window, and a page draws into its own elements."),
}

TEXT_TRACK_BINDINGS = {
    "kind": ("kind", "Bound."),
    "label": ("label", "Bound."),
    "language": ("language", "Bound."),
    "id": ("id", "Bound."),
    "mode": ("mode", "Bound."),
    "set_mode": ("mode", "Bound."),
    "AddCue": ("addCue", "Bound with every styled cue field."),
    "AddBitmapCue": ("addBitmapCue", "Bound."),
    "RemoveCue": ("removeCue", "Bound."),
    "cues": ("getCues", "Bound as LuxStyledCue snapshots."),
    "CueCount": ("getCues", "Bound through the cue snapshot."),
    "CueAt": ("getCues", "Bound through the cue snapshot."),
    "active_cues": ("getActiveCues", "Bound as LuxTextCue snapshots."),
    "ActiveCueCount": ("getActiveCues", "Bound through the active cue snapshot."),
    "ActiveCueAt": ("getActiveCues", "Bound through the active cue snapshot."),
    "LoadSubRip": (None, "Excluded because addTextTrackFromUrl loads and decodes SubRip files inside the engine."),
    "LoadSubRipWithConverter": (None, "Excluded because the player supplies its port converter when loading SubRip tracks."),
    "SetEncodingOverride": (None, "Excluded because the text.encoding_override setting reaches it through setSetting."),
    "TextEncoding": (None, "Excluded because the detected encoding is a diagnostic that the C ABI does not carry."),
    "TextEncodingConfidence": (None, "Excluded because the detection confidence is a diagnostic that the C ABI does not carry."),
    "Update": (None, "Excluded because the player updates its own tracks from the media time."),
    "bitmap_cues": (None, "Excluded because bitmap cues reach the page through the caption frame that LuxCaptions draws."),
    "ActiveBitmapCues": (None, "Excluded because bitmap cues reach the page through the caption frame that LuxCaptions draws."),
    "memory_usage_bytes": (None, "Excluded because the text track memory budget is internal to the engine."),
    "MemoryBudgetBytes": (None, "Excluded because the text track memory budget is internal to the engine."),
    "AddCueChangeListener": (None, "Excluded because texttrackschange events and the caption frame report cue changes."),
}


def declarations(header, class_name):
    content = header.read_text(encoding="utf-8")
    body = content.split(f"class {class_name} {{", 1)[1]
    body = body.split("\n};", 1)[0]
    body = body.split(" public:", 1)[-1].split(" private:", 1)[0]
    return set(re.findall(
        r"\b(?:void|bool|char|short|int|long|float|double|size_t|"
        r"u?int(?:8|16|32|64)_t|std::\w+(?:<[^;{}]+>)?|[A-Z]\w+)"
        r"(?:\s*[*&][\s*&]*|\s+)(\w+)\s*\(", body))


def text_track_members():
    content = DECLARATIONS.read_text(encoding="utf-8")
    body = content.split("export class LuxTextTrack {", 1)[1].split("\n}", 1)[0]
    members = set()
    for line in body.splitlines():
        line = line.strip()
        if line.startswith("private ") or not line:
            continue
        match = re.match(r"(?:readonly\s+)?(\w+)", line)
        if match:
            members.add(match.group(1))
    return members


def event_name(struct):
    return struct.removesuffix("Event").lower()


def check_classified(kind, declared, classified):
    missing = sorted(declared - set(classified))
    if missing:
        raise RuntimeError(f"Unclassified {kind} declarations: " + ", ".join(missing))
    stale = sorted(set(classified) - declared)
    if stale:
        raise RuntimeError(f"Stale {kind} classifications: " + ", ".join(stale))


def report():
    player_declarations = declarations(PLAYER_HEADER, "Player") - {"Player"}
    check_classified("Player", player_declarations, PLAYER_BINDINGS)
    bindings = json.loads(BINDINGS.read_text(encoding="utf-8"))
    methods = {name for name, _ in bindings["methods"]}
    unbound = sorted({member for members, _ in PLAYER_BINDINGS.values() for member in members or []} - methods)
    if unbound:
        raise RuntimeError("Player bindings name missing LuxPlayer members: " + ", ".join(unbound))

    track_declarations = declarations(TEXT_TRACK_HEADER, "TextTrack") - {"TextTrack"}
    check_classified("TextTrack", track_declarations, TEXT_TRACK_BINDINGS)
    track_members = text_track_members()
    unbound = sorted({member for member, _ in TEXT_TRACK_BINDINGS.values() if member} - track_members)
    if unbound:
        raise RuntimeError("TextTrack bindings name missing LuxTextTrack members: " + ", ".join(unbound))

    events = re.findall(r"struct (\w+Event)\s*\{", EVENTS_HEADER.read_text(encoding="utf-8"))
    unbound = sorted({event_name(event) for event in events} - set(bindings["events"]))
    if unbound:
        raise RuntimeError("Events missing from web/bindings.json: " + ", ".join(unbound))

    c_functions = set(re.findall(r"^\w[\w ]*?\b(lux_\w+)\(", C_API_HEADER.read_text(encoding="utf-8"), re.M))
    player_exports = re.search(r'set\(_lux_web_exports\s+"([^"]*)"\)', WEB_CMAKE.read_text(encoding="utf-8"))
    if player_exports is None:
        raise RuntimeError("web/CMakeLists.txt does not set _lux_web_exports")
    exports = {name[1:] for name in re.findall(r"'(_lux_\w+)'", player_exports.group(1))}
    module = set(re.findall(r"readonly _(lux_\w+)\??:", DECLARATIONS.read_text(encoding="utf-8")))
    for label, names in (("exported by web/CMakeLists.txt", exports), ("declared on LuxModule", module)):
        missing = sorted(c_functions - names)
        if missing:
            raise RuntimeError(f"C ABI functions not {label}: " + ", ".join(missing))
    extra = sorted(exports - c_functions)
    if extra:
        raise RuntimeError("Functions exported by web/CMakeLists.txt but not in the C ABI: " + ", ".join(extra))

    lines = [
        "# JavaScript binding coverage",
        "",
        "Generated by `tools/web/js_coverage.py` from the installed C++ player headers, the C ABI header and",
        "`web/bindings.json`.",
        "",
        "## Player declarations",
        "",
        "| C++ declaration | JavaScript surface | Status | Reason |",
        "|---|---|---|---|",
    ]
    for name in sorted(PLAYER_BINDINGS):
        members, reason = PLAYER_BINDINGS[name]
        status = "Not applicable" if members is None else "Bound"
        surface = ", ".join(f"`LuxPlayer.{member.split(' ')[-1]}`" for member in members or []) or "—"
        lines.append(f"| `Player::{name}` | {surface} | {status} | {reason} |")
    lines.extend([
        "",
        "## Text track declarations",
        "",
        "| C++ declaration | JavaScript surface | Status | Reason |",
        "|---|---|---|---|",
    ])
    for name in sorted(TEXT_TRACK_BINDINGS):
        member, reason = TEXT_TRACK_BINDINGS[name]
        status = "Bound" if member else "Excluded"
        surface = f"`LuxTextTrack.{member}`" if member else "—"
        lines.append(f"| `TextTrack::{name}` | {surface} | {status} | {reason} |")
    lines.extend(["", "## Events", "", "| C++ event | JavaScript event | Status |", "|---|---|---|"])
    for event in events:
        lines.append(f"| `{event}` | `{event_name(event)}` | Bound |")
    lines.extend([
        "",
        "## C ABI",
        "",
        f"All {len(c_functions)} functions of `umbra/c_api/c_api.h` are exported from the Wasm module and declared on",
        "`LuxModule`. `dispose()` releases each player and text track handle, and a `FinalizationRegistry` only",
        "reports handles that were never disposed.",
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
            raise SystemExit("JavaScript binding coverage report is stale")
    elif arguments.output:
        arguments.output.write_text(result, encoding="utf-8")
    else:
        sys.stdout.write(result)


if __name__ == "__main__":
    main()
