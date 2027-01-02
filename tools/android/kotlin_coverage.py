import argparse
import collections
import json
import pathlib
import re
import sys

from cpp_inventory import installed_headers, public_declarations

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/web"))

from js_coverage import check_classified, declarations


PLAYER_INCLUDE = ROOT / "umbra/player/include/umbra/player"
PLAYER_HEADER = PLAYER_INCLUDE / "player.h"
TEXT_TRACK_HEADER = PLAYER_INCLUDE / "text_track.h"
EVENTS_HEADER = PLAYER_INCLUDE / "events.h"
C_API_HEADER = ROOT / "umbra/c_api/include/umbra/c_api/c_api.h"
ANDROID_DIRECTORY = ROOT / "antumbra/android"
JNI_DIRECTORY = ANDROID_DIRECTORY / "core/src/main/cpp"
KOTLIN_API = ANDROID_DIRECTORY / "core/api/lux-core.api"
COVERAGE_REPORT = ROOT / "docs/api/kotlin/bindings-coverage.md"
CPP_CLASSIFICATIONS = pathlib.Path(__file__).with_name("kotlin_cpp_classifications.json")

KOTLIN_COMMENTS_AND_LITERALS = re.compile(
    r'"""[\s\S]*?"""|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|//[^\n]*|/\*'
)
KOTLIN_BLOCK_COMMENT_DELIMITER = re.compile(r"/\*|\*/")

PLAYER_BINDINGS = {
    "Create": (["LuxPlayer.<init>"], "Bound through lux_player_create."),
    "src": (["LuxPlayer.source"], "Bound."),
    "set_src": (["LuxPlayer.source="], "Bound."),
    "Load": (["LuxPlayer.load", "LuxPlayer.prepare"], "Bound. `prepare` also sets the source and suspends until its metadata is loaded."),
    "CanPlayType": (["LuxPlayer.canPlayType"], "Bound as LuxCanPlayType."),
    "network_state": (["LuxPlayer.networkState"], "Bound as the numeric value."),
    "Play": (["LuxPlayer.play", "LuxPlayer.awaitPlay"], "Bound. `awaitPlay` suspends until the request settles."),
    "Pause": (["LuxPlayer.pause"], "Bound."),
    "paused": (["LuxPlayer.paused"], "Bound."),
    "ended": (["LuxPlayer.ended"], "Bound."),
    "autoplay": (["LuxPlayer.autoplay"], "Bound."),
    "set_autoplay": (["LuxPlayer.autoplay="], "Bound."),
    "loop": (["LuxPlayer.loop"], "Bound."),
    "set_loop": (["LuxPlayer.loop="], "Bound."),
    "current_time": (["LuxPlayer.currentTime"], "Bound."),
    "set_current_time": (["LuxPlayer.currentTime="], "Bound."),
    "FastSeek": (["LuxPlayer.fastSeek"], "Bound."),
    "seeking": (["LuxPlayer.seeking"], "Bound."),
    "duration": (["LuxPlayer.duration"], "Bound."),
    "buffered": (["LuxPlayer.buffered"], "Bound as a list of LuxTimeRange values."),
    "seekable": (["LuxPlayer.seekable"], "Bound as a list of LuxTimeRange values."),
    "ready_state": (["LuxPlayer.readyState"], "Bound as the numeric value."),
    "preload": (["LuxPlayer.preload"], "Bound as LuxPreload."),
    "set_preload": (["LuxPlayer.preload="], "Bound as LuxPreload."),
    "playback_rate": (["LuxPlayer.playbackRate"], "Bound."),
    "set_playback_rate": (["LuxPlayer.playbackRate="], "Bound."),
    "default_playback_rate": (["LuxPlayer.defaultPlaybackRate"], "Bound."),
    "set_default_playback_rate": (["LuxPlayer.defaultPlaybackRate="], "Bound."),
    "preserves_pitch": (["LuxPlayer.preservesPitch"], "Bound."),
    "set_preserves_pitch": (["LuxPlayer.preservesPitch="], "Bound."),
    "volume": (["LuxPlayer.volume"], "Bound."),
    "set_volume": (["LuxPlayer.volume="], "Bound."),
    "muted": (["LuxPlayer.muted"], "Bound."),
    "set_muted": (["LuxPlayer.muted="], "Bound."),
    "error": (["LuxPlayer.error"], "Bound as LuxPlayerError with the catalogue code."),
    "text_tracks": (["LuxPlayer.textTracks"], "Bound as LuxTextTrack snapshots."),
    "AddTextTrack": (["LuxPlayer.addTextTrack"], "Bound."),
    "AddTextTrackFromUrl": (["LuxPlayer.addTextTrackFromUrl"], "Bound."),
    "RemoveTextTrack": (["LuxPlayer.removeTextTrack"], "Bound."),
    "audio_tracks": (["LuxPlayer.audioTracks"], "Bound as LuxAudioTrack snapshots."),
    "video_tracks": (["LuxPlayer.videoTracks"], "Bound as LuxVideoTrack snapshots."),
    "SelectAudioTrack": (["LuxPlayer.selectAudioTrack"], "Bound."),
    "SelectVideoTrack": (["LuxPlayer.selectVideoTrack"], "Bound."),
    "ClearVideoTrackSelection": (["LuxPlayer.clearVideoTrackSelection"], "Bound."),
    "GetStartDate": (["LuxPlayer.startDateMillis"], "Bound; null without a wall-clock mapping."),
    "DateAt": (["LuxPlayer.dateAtMillis"], "Bound; null without a wall-clock mapping."),
    "SeekToLive": (["LuxPlayer.seekToLive"], "Bound."),
    "is_at_live_edge": (["LuxPlayer.isAtLiveEdge"], "Bound."),
    "live_latency": (["LuxPlayer.liveLatency"], "Bound; null when the presentation is not live."),
    "target_latency": (["LuxPlayer.targetLatency"], "Bound; null when the presentation is not live."),
    "content_time": (["LuxPlayer.contentTime"], "Bound."),
    "SeekToContentTime": (["LuxPlayer.seekToContentTime"], "Bound."),
    "SetStitchedAdBreaks": (["LuxPlayer.setStitchedAdBreaks"], "Bound."),
    "SetServerGuidedAdBreaks": (["LuxPlayer.setServerGuidedAdBreaks"], "Bound."),
    "SetClientSideAdBreaks": (["LuxPlayer.setClientSideAdBreaks"], "Bound."),
    "ReportClientSideAdBreak": (["LuxPlayer.reportClientSideAdBreak"], "Bound."),
    "EndClientSideAdBreak": (["LuxPlayer.endClientSideAdBreak"], "Bound."),
    "ad_breaks": (["LuxPlayer.adBreaks"], "Bound as LuxAdBreak snapshots."),
    "current_ad_break": (["LuxPlayer.currentAdBreak"], "Bound; null outside a break."),
    "current_ad_break_time": (["LuxPlayer.currentAdBreakTime"], "Bound; NaN outside a break."),
    "CanSkipAdBreak": (["LuxPlayer.canSkipAdBreak"], "Bound."),
    "SkipAdBreak": (["LuxPlayer.skipAdBreak"], "Bound."),
    "SetAdTimeMapping": (["LuxPlayer.setAdTimeMapping"], "Bound."),
    "AddAdRestrictionListener": (["LuxPlayer.adRestrictions"], "Bound as a Flow of LuxAdRestriction values."),
    "AddTimedMetadataListener": (["LuxPlayer.timedMetadata"], "Bound as a Flow of LuxTimedMetadata values."),
    "Statistics": (["LuxPlayer.statistics"], "Bound as a LuxStatistics snapshot."),
    "settings": (["LuxPlayer.getSetting", "LuxPlayer.setSetting", "LuxPlayer.setAppSetting", "LuxPlayer.resetUserSetting"], "Bound with string keys and the generated typed keys."),
    "AddEventListener": (["LuxPlayer.events", "LuxPlayer.listener="], "Bound as a SharedFlow and a listener."),
    "DispatchEvents": ([], "The player drains the event queue itself on its application Looper."),
    "SetVideoOutput": (["LuxPlayer.setVideoSurface"], "Bound with the Surface that hosts the picture, or null to detach."),
}

TEXT_TRACK_BINDINGS = {
    "kind": (["LuxTextTrack.kind"], "Bound."),
    "label": (["LuxTextTrack.label"], "Bound."),
    "language": (["LuxTextTrack.language"], "Bound."),
    "id": (["LuxTextTrack.id"], "Bound."),
    "mode": (["LuxTextTrack.mode"], "Bound."),
    "set_mode": (["LuxPlayer.setTextTrackMode"], "Bound."),
    "AddCue": (["LuxPlayer.addCue"], "Bound."),
    "AddBitmapCue": (["LuxPlayer.addBitmapCue"], "Bound."),
    "RemoveCue": (["LuxPlayer.removeCue"], "Bound."),
    "cues": (["LuxPlayer.cues"], "Bound as LuxTextCue snapshots."),
    "CueCount": (["LuxPlayer.cues"], "Bound through the cue snapshot."),
    "CueAt": (["LuxPlayer.cues"], "Bound through the cue snapshot."),
    "active_cues": (["LuxPlayer.activeCues"], "Bound as LuxActiveCue snapshots."),
    "ActiveCueCount": (["LuxPlayer.activeCues"], "Bound through the active cue snapshot."),
    "ActiveCueAt": (["LuxPlayer.activeCues"], "Bound through the active cue snapshot."),
    "bitmap_cues": (["LuxPlayer.takeCaptionFrame"], "Bitmap cues that are showing are part of the caption frame."),
    "ActiveBitmapCues": (["LuxPlayer.takeCaptionFrame"], "Bitmap cues that are showing are part of the caption frame."),
    "LoadSubRip": (None, "Excluded because addTextTrackFromUrl loads and decodes SubRip files inside the engine."),
    "LoadSubRipWithConverter": (None, "Excluded because the player supplies its port converter when loading SubRip tracks."),
    "SetEncodingOverride": (None, "Excluded because the text.encoding_override setting reaches it through setSetting."),
    "TextEncoding": (None, "Excluded because the C ABI does not carry the detected encoding."),
    "TextEncodingConfidence": (None, "Excluded because the C ABI does not carry the detection confidence."),
    "Update": (None, "Excluded because the player updates its own tracks from the media time."),
    "memory_usage_bytes": (None, "Excluded because the text track memory budget is internal to the engine."),
    "MemoryBudgetBytes": (None, "Excluded because the text track memory budget is internal to the engine."),
    "AddCueChangeListener": (None, "Excluded because text track events and the caption frame report cue changes."),
}

PUBLIC_TYPES = {
    "AdBreakInfo": (["LuxAdBreak"], "Bound."),
    "AdRestriction": (["LuxAdRestriction"], "Bound."),
    "AdRestrictionKind": (["LuxAdRestrictionKind"], "Bound."),
    "AdTimeMapping": (["LuxAdTimeMapping"], "Bound."),
    "AssCuePlacement": (["LuxAssCuePlacement"], "Bound."),
    "AudioTrack": (["LuxAudioTrack"], "Bound."),
    "AudioTrackKind": (["LuxAudioTrackKind"], "Bound."),
    "BitmapCue": (["LuxBitmapCue"], "Bound."),
    "CanPlayTypeResult": (["LuxCanPlayType"], "Bound."),
    "ClientSideAdBreak": (["LuxClientSideAdBreak"], "Bound."),
    "CueRegionMode": (["LuxCueRegion"], "Bound as part of LuxCueRegion."),
    "DrmSessionInfo": (["LuxQueueEntry$Event.detail"], "Bound as JSON in the event detail."),
    "ElementState": (["LuxEvent.currentTime", "LuxEvent.duration"], "Bound on every event; the other members are player properties."),
    "EventType": (["LuxEventType"], "Bound."),
    "FastSeekSnap": (["LuxPlayer.setSetting"], "Bound through the playback.seek.fast_mode_snap setting."),
    "ServerGuidedAdBreak": (["LuxServerGuidedAdBreak"], "Bound."),
    "KeyStatus": (["LuxQueueEntry$Event.detail"], "Bound as JSON in the event detail."),
    "KeyStatusEntry": (["LuxQueueEntry$Event.detail"], "Bound as JSON in the event detail."),
    "LogLevel": (["LuxLogLevel"], "Bound."),
    "LogRecord": (["LuxLogRecord"], "Bound."),
    "LogSink": (["LuxLogSink"], "Bound; records are posted to the player's looper."),
    "MediaError": (["LuxPlayerError"], "Bound."),
    "MediaErrorCode": (["LuxMediaErrorCode"], "Bound."),
    "MetricStability": (None, "Excluded because the C ABI carries no stability marker."),
    "NetworkState": (["LuxPlayer.networkState"], "Bound as the numeric value."),
    "PlayCallback": (["LuxPlayer.awaitPlay"], "Bound as a suspending call."),
    "PlayResult": (["LuxPlayResult", "LuxPlayException"], "Bound."),
    "PlayResultCode": (["LuxPlayResult"], "Bound."),
    "PlaybackPathKind": (["LuxPlaybackPath"], "Bound."),
    "PlaybackPathReason": (["LuxPlaybackPathReason"], "Bound."),
    "Player": (["LuxPlayer"], "Bound."),
    "PlayerOptions": (None, "Excluded because the LuxPlayer constructor supplies the task runner, headless mode and the log and trace sinks, while preroll, the audible rate limits, the autoplay gate, evidence capture, the CA bundle path and the headless display size are not in the C ABI."),
    "Preload": (["LuxPreload"], "Bound."),
    "ReadyState": (["LuxPlayer.readyState"], "Bound as the numeric value."),
    "RenditionCapReason": (["LuxRenditionCapReason"], "Bound."),
    "SettingValue": (["LuxSettingValue", "LuxSettingKey"], "Bound as typed setting keys."),
    "Settings": (["LuxPlayer.getSetting", "LuxPlayer.setSetting"], "Bound."),
    "SharedBitmapCue": (["LuxPlayer.takeCaptionFrame"], "Bound as part of the caption frame."),
    "Statistic": (["LuxStatistics"], "Bound as nullable values."),
    "StatisticsSnapshot": (["LuxStatistics"], "Bound."),
    "StitchedAdBreak": (["LuxStitchedAdBreak"], "Bound."),
    "StyledTextRun": (["LuxTextRun"], "Bound."),
    "TextEmphasis": (["LuxTextRun"], "Bound as the emphasis properties of LuxTextRun."),
    "TextEmphasisPosition": (["LuxTextEmphasisPosition"], "Bound."),
    "TextEmphasisStyle": (["LuxTextEmphasisStyle"], "Bound."),
    "TextEmphasisSymbol": (["LuxTextEmphasisSymbol"], "Bound."),
    "Subscription": (["LuxPlayer.events", "LuxPlayer.listener="], "Flow collection and the listener property own event observation."),
    "TextCue": (["LuxTextCue"], "Bound."),
    "TextTrack": (["LuxTextTrack"], "Bound as snapshots; the player holds the operations."),
    "TextTrackKind": (["LuxTextTrackKind"], "Bound."),
    "TextTrackList": (["LuxPlayer.textTracks"], "Bound as a list."),
    "TextTrackListEventType": (["LuxTextTrackAddEvent", "LuxTextTrackRemoveEvent", "LuxTextTracksChangeEvent"], "Bound as events."),
    "TextTrackMode": (["LuxTextTrackMode"], "Bound."),
    "TimeRange": (["LuxTimeRange"], "Bound."),
    "TimeRanges": (["LuxPlayer.buffered", "LuxPlayer.seekable"], "Bound as lists."),
    "TimedMetadata": (["LuxTimedMetadata"], "Bound."),
    "TimedMetadataKind": (["LuxTimedMetadataKind"], "Bound."),
    "TraceCategory": (["LuxDiagnosticCategory"], "Bound as LuxDiagnosticCategory, shared by logs and traces."),
    "TracePhase": (["LuxTracePhase"], "Bound."),
    "TraceRecord": (["LuxTraceRecord"], "Bound."),
    "TraceSink": (["LuxTraceSink"], "Bound; records are posted to the player's looper."),
    "UnstableDebugStatistics": (["LuxStatistics"], "Bound with the members the C ABI carries."),
    "VideoCodecFamily": (["LuxVideoCodecFamily"], "Bound."),
    "VideoDynamicRange": (["LuxVideoDynamicRange"], "Bound."),
    "VideoOutputResult": (["LuxPlayer.setVideoSurface"], "Bound as success or the LuxStatus of the thrown LuxException."),
    "VideoTrack": (["LuxVideoTrack"], "Bound."),
    "VideoTrackKind": (["LuxVideoTrackKind"], "Bound."),
}

CLASSIFICATION_STATUSES = {"Bound", "Follow-up", "Internal", "Proposed exclusion"}

C_API_EXCLUSIONS = {
    "lux_player_poll_entry": "Superseded by lux_player_poll_entry_with_detail, which the bindings call.",
    "lux_player_poll_event": "Superseded by lux_player_poll_entry_with_detail, which the bindings call.",
    "lux_player_read_caption_bitmap": "Excluded until the Compose renderer draws bitmap cues.",
    "lux_player_set_playback_report_enabled": "Excluded until the Compose renderer draws the statistics panel.",
    "lux_player_get_playback_report": "Excluded until the Compose renderer draws the statistics panel.",
    "lux_ui_show_panel": "Excluded until the Compose renderer draws application panels.",
}


def public_types(directory):
    names = set()
    for header in sorted(directory.glob("*.h")):
        content = header.read_text(encoding="utf-8")
        names.update(re.findall(
            r"^(?:class|struct|enum class|enum) ([A-Z]\w*)(?: final)?(?: : [^{;\n]+)? \{", content, re.M))
        names.update(re.findall(r"^using ([A-Z]\w*)\s*=", content, re.M))
    return {name for name in names if name == "EventType" or not name.endswith("Event")}


def kotlin_api(path):
    classes = {}
    members = None
    for line in path.read_text(encoding="utf-8").splitlines():
        declared = re.match(r"public [\w ]*?(?:class|interface) cat/lux/(?:core/)?([\w$]+)", line)
        if declared:
            members = classes.setdefault(declared[1], set())
        elif line == "}":
            members = None
        elif members is not None:
            member = re.match(r"\tpublic [\w ]*?(?:fun|field) (\S+)", line)
            if member:
                members.add(member[1])
    return classes


def is_reachable(surface, classes):
    owner, _, member = surface.partition(".")
    if owner not in classes:
        return False
    if not member:
        return True
    name = member.removesuffix("=")
    accessor = name[:1].upper() + name[1:]
    if member.endswith("="):
        return f"set{accessor}" in classes[owner]
    return name in classes[owner] or f"get{accessor}" in classes[owner]


def check_surfaces(kind, bindings, classes):
    missing = sorted({
        surface
        for surfaces, _ in bindings.values()
        for surface in surfaces or []
        if not is_reachable(surface, classes)
    })
    if missing:
        raise RuntimeError(f"{kind} bindings name missing Kotlin API: " + ", ".join(missing))


KOTLIN_PARAMETER = r"[a-zA-Z_]\w*(?:\s*:\s*[a-zA-Z_]\w*\??)?"
KOTLIN_PARAMETERS = rf"{KOTLIN_PARAMETER}(?:\s*,\s*{KOTLIN_PARAMETER})*"
KOTLIN_RECEIVER_TOKENS = re.compile(
    rf"\bfun\s+[a-zA-Z_]\w*\s*\(\s*(?P<function_parameters>{KOTLIN_PARAMETERS})\s*,?\s*\)"
    r"(?:\s*:\s*[a-zA-Z_]\w*\??)?\s*\{"
    rf"|(?P<scope>\{{)(?:\s*(?P<parameters>{KOTLIN_PARAMETERS})\s*,?\s*->)?"
    r"|(?P<end>\})"
    r"|\b(?:val|var)\s+(?P<local>[a-zA-Z_]\w*)(?:\s*:\s*(?P<type>[a-zA-Z_]\w*))?"
    r"|(?<![.\w])(?P<receiver>[a-zA-Z_]\w*)\s*\??\.\s*(?P<member>[a-zA-Z_]\w*)\b"
    r"(?P<write>\s*=(?!=))?"
    r"|\b(?P<constructor>LuxPlayer)\s*(?=\()"
)


def references_in_source(code):
    scopes = [{}]
    for token in KOTLIN_RECEIVER_TOKENS.finditer(code):
        if token["scope"] or token["function_parameters"]:
            scope = {}
            parameters = token["parameters"] or token["function_parameters"] or ""
            for parameter in parameters.split(","):
                name, _, owner = parameter.partition(":")
                if name:
                    scope[name.strip()] = owner.strip().removesuffix("?")
            scopes.append(scope)
        elif token["end"]:
            scopes.pop()
        elif token["local"]:
            scopes[-1][token["local"]] = token["type"]
        elif token["constructor"]:
            yield f'{token["constructor"]}.<init>'
        else:
            for scope in reversed(scopes):
                if token["receiver"] in scope:
                    owner = scope[token["receiver"]]
                    if owner:
                        suffix = "=" if token["write"] else ""
                        yield f'{owner}.{token["member"]}{suffix}'
                    break


def strip_comments_and_literals(code):
    parts = []
    position = 0
    while token := KOTLIN_COMMENTS_AND_LITERALS.search(code, position):
        parts.extend((code[position:token.start()], " "))
        position = token.end()
        if token[0] == "/*":
            depth = 1
            for delimiter in KOTLIN_BLOCK_COMMENT_DELIMITER.finditer(code, position):
                depth += 1 if delimiter[0] == "/*" else -1
                if depth == 0:
                    position = delimiter.end()
                    break
            else:
                position = len(code)
    parts.append(code[position:])
    return "".join(parts)


def instrumented_references(directory):
    references = set()
    for source in directory.glob("*/src/androidTest/**/*.kt"):
        code = strip_comments_and_literals(source.read_text(encoding="utf-8"))
        references.update(references_in_source(code))
    return references


def check_instrumented_bindings(kind, bindings, references):
    missing = []
    for declaration, (surfaces, _) in sorted(bindings.items()):
        if not surfaces:
            continue
        if references.isdisjoint(surfaces):
            missing.append(f"{declaration} ({', '.join(surfaces)})")
    if missing:
        raise RuntimeError(f"{kind} bindings missing from instrumented Kotlin tests: " + ", ".join(missing))


def jni_identifiers(directory):
    names = set()
    for source in sorted(directory.iterdir()):
        if source.suffix in (".cc", ".h"):
            content = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', source.read_text(encoding="utf-8"))
            names.update(re.findall(r"\blux_\w+", content))
    return names


def c_api_functions():
    return set(re.findall(r"^\w[\w ]*?\b(lux_\w+)\(", C_API_HEADER.read_text(encoding="utf-8"), re.M))


def check_c_api():
    functions = c_api_functions()
    called = jni_identifiers(JNI_DIRECTORY) & functions
    stale = sorted(set(C_API_EXCLUSIONS) - (functions - called))
    if stale:
        raise RuntimeError("Stale C ABI exclusions: " + ", ".join(stale))
    unbound = sorted(functions - called - set(C_API_EXCLUSIONS))
    if unbound:
        raise RuntimeError("C ABI functions neither bound by JNI nor excluded: " + ", ".join(unbound))
    return len(called)


def additional_declarations(events):
    player_namespace = "umbra::player::"
    tracked = collections.Counter(
        [player_namespace + name for name in (*PUBLIC_TYPES, *events)]
        + [player_namespace + "Player::" + name for name in PLAYER_BINDINGS]
        + [player_namespace + "TextTrack::" + name for name in TEXT_TRACK_BINDINGS]
    )
    tracked[player_namespace + "Player::settings"] = 2
    results = {}
    for name, path in installed_headers(ROOT):
        if name in results:
            raise RuntimeError(f"Installed C++ header appears twice: {name}")
        declarations = public_declarations(path)
        if name.startswith("umbra/player/"):
            declarations -= tracked
        if name == "umbra/c_api/c_api.h":
            declarations -= collections.Counter(c_api_functions())
        results[name] = declarations
    return results


def kotlin_constant(symbol):
    return re.sub(r"^(?:k(?=[A-Z])|LUX_ERROR_)", "", symbol).replace("_", "").lower()


def check_generated_bindings(header, classification, classes):
    owner = classification.get("kotlin")
    if owner not in classes:
        raise RuntimeError(f"{header}: bound declarations name a missing Kotlin class: {owner}")
    members = {member.lower() for member in classes[owner]}
    missing = sorted(
        symbol
        for names in classification["symbols"].values()
        for symbol in names.split()
        if symbol != owner and kotlin_constant(symbol) not in members
    )
    if missing:
        raise RuntimeError(f"{header}: missing Kotlin members in {owner}: " + ", ".join(missing))


def check_cpp_classifications(declarations, classes):
    classifications = json.loads(CPP_CLASSIFICATIONS.read_text(encoding="utf-8"))
    check_classified("installed C++ header", set(declarations), classifications)
    rows = []
    for header, symbols in sorted(declarations.items()):
        recorded = collections.Counter()
        for classification in classifications[header]:
            if classification["status"] not in CLASSIFICATION_STATUSES:
                raise RuntimeError(f"{header}: unknown classification status: {classification['status']}")
            if classification["status"] == "Bound":
                check_generated_bindings(header, classification, classes)
            group = collections.Counter(
                owner + name for owner, members in classification["symbols"].items()
                for name in members.split()
            )
            overlap = sorted(recorded.keys() & group.keys())
            if overlap:
                raise RuntimeError(f"{header}: multiple classifications: " + ", ".join(overlap))
            recorded.update(group)
            rows.append((header, sum(group.values()), classification["status"], classification["reason"]))
        if symbols != recorded:
            details = []
            for label, difference in (
                ("unclassified declarations", symbols - recorded),
                ("stale classifications", recorded - symbols),
            ):
                if difference:
                    details.append(label + ": " + ", ".join(sorted(difference.elements())))
            raise RuntimeError(f"{header}: " + "; ".join(details))
    return rows


def table(title, column, prefix, bindings):
    lines = ["", f"## {title}", "", f"| {column} | Kotlin surface | Status | Reason |", "|---|---|---|---|"]
    for name, (surfaces, reason) in sorted(bindings.items()):
        status = "Excluded" if surfaces is None else "Bound" if surfaces else "Internal"
        surface = ", ".join(f"`{item.removesuffix('=')}`" for item in surfaces or []) or "—"
        lines.append(f"| `{prefix}{name}` | {surface} | {status} | {reason} |")
    return lines


def report():
    classes = kotlin_api(KOTLIN_API)
    check_classified("Player", declarations(PLAYER_HEADER, "Player") - {"Player"}, PLAYER_BINDINGS)
    check_classified("TextTrack", declarations(TEXT_TRACK_HEADER, "TextTrack") - {"TextTrack"}, TEXT_TRACK_BINDINGS)
    check_classified("public type", public_types(PLAYER_INCLUDE), PUBLIC_TYPES)
    check_surfaces("Player", PLAYER_BINDINGS, classes)
    check_surfaces("TextTrack", TEXT_TRACK_BINDINGS, classes)
    check_surfaces("Public type", PUBLIC_TYPES, classes)
    events = re.findall(r"^struct (\w+Event) \{", EVENTS_HEADER.read_text(encoding="utf-8"), re.M)
    unbound = sorted(event for event in events if f"Lux{event}" not in classes)
    if unbound:
        raise RuntimeError("Events without a Kotlin class: " + ", ".join(unbound))
    called = check_c_api()
    additional = check_cpp_classifications(additional_declarations(events), classes)

    lines = [
        "# Kotlin binding coverage",
        "",
        "Generated by `tools/android/kotlin_coverage.py` from the installed headers,",
        "the JNI sources and the Kotlin binary-compatibility baseline.",
        "",
        "A bound surface is a public class or member listed in `antumbra/android/core/api/lux-core.api`.",
        "The report records what an application can call, not what plays on Android today.",
    ]
    lines.extend(table("Player declarations", "C++ declaration", "Player::", PLAYER_BINDINGS))
    lines.extend(table("Text track declarations", "C++ declaration", "TextTrack::", TEXT_TRACK_BINDINGS))
    lines.extend(["", "## Events", "", "| C++ event | Kotlin class | Status |", "|---|---|---|"])
    lines.extend(f"| `{event}` | `Lux{event}` | Bound |" for event in events)
    lines.extend([
        "",
        "Every event carries its sequence, current time and duration. Error and warning events add the error code.",
        "Track events carry the track identifier and DRM session events the session as JSON, both in",
        "`LuxQueueEntry.Event.detail`. The C ABI does not carry the remaining payload members.",
    ])
    lines.extend(table("Public types", "C++ type", "", PUBLIC_TYPES))
    lines.extend([
        "",
        "## Other installed declarations",
        "",
        "`tools/android/kotlin_cpp_classifications.json` lists the names covered by each row.",
        "Proposed exclusions await maintainer review.",
        "",
        "| Installed header | Declarations | Status | Reason |",
        "|---|---:|---|---|",
    ])
    lines.extend(f"| `{header}` | {count} | {status} | {reason} |"
                 for header, count, status, reason in additional)
    lines.extend([
        "",
        "## C ABI functions",
        "",
        f"The JNI sources call {called} C ABI functions. These are not called.",
        "",
        "| C ABI function | Reason |",
        "|---|---|",
    ])
    lines.extend(f"| `{name}` | {reason} |" for name, reason in sorted(C_API_EXCLUSIONS.items()))
    lines.append("")
    return "\n".join(lines)


def check_report(result):
    references = instrumented_references(ANDROID_DIRECTORY)
    check_instrumented_bindings("Player", PLAYER_BINDINGS, references)
    check_instrumented_bindings("TextTrack", TEXT_TRACK_BINDINGS, references)
    if COVERAGE_REPORT.read_text(encoding="utf-8") != result:
        raise SystemExit("Kotlin binding coverage report is stale; run tools/android/kotlin_coverage.py --output")


def check_installed_headers(directory):
    installed = sorted(path.relative_to(directory).as_posix() for path in directory.rglob("*") if not path.is_dir())
    if not installed:
        raise RuntimeError(f"No installed headers in {directory}")
    missed = set(installed) - {name for name, _ in installed_headers(ROOT)}
    if missed:
        raise RuntimeError("CMake installed headers that the coverage scan did not find: " + ", ".join(sorted(missed)))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--output", action="store_true")
    parser.add_argument("--installed-headers", type=pathlib.Path)
    arguments = parser.parse_args()
    if arguments.installed_headers:
        check_installed_headers(arguments.installed_headers)
        return
    result = report()
    if arguments.check:
        check_report(result)
    elif arguments.output:
        COVERAGE_REPORT.write_text(result, encoding="utf-8")
    else:
        sys.stdout.write(result)


if __name__ == "__main__":
    main()
