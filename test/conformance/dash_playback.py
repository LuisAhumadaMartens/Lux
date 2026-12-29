import argparse
import collections
import contextlib
import json
import math
import os
import pathlib
import subprocess
import sys
import tempfile

from evidence_playback import (
    LOG_NAME,
    PLAYER_OUTPUT_NAME,
    HarnessError,
    LoopbackServer,
    evidence,
    player_command,
    resolve_clip,
    run_player,
)


OUTPUT_TOLERANCE_US = 500_000
PLAYER_TIMEOUT_SECONDS = 60
LIVE_PERIOD_US = 60_000_000
LIVE_BOUNDARIES = 5
LIVE_PLAYBACK_MS = 380_000
LIVE_PLAYER_TIMEOUT_SECONDS = 440
MAX_OUTPUT_WAIT_NS = 500_000_000
BOUNDARY_TOLERANCE_US = 1_000


def verify_playback(log, end_us, audio_only, boundary_us=None):
    if log.of_kind("lost"):
        raise HarnessError("the playback log lost records")
    events = log.of_kind("media_event")
    if log.of_kind("seek") or any(event.get("event") == "seeking" for event in events):
        raise HarnessError("playback sought during a from-start run")
    if not audio_only and any(record.get("reason") == "refused"
                              for record in log.of_kind("video_dropped")):
        raise HarnessError("the video sink refused a frame")
    audio = log.of_kind("audio_rendered")
    if audio and any(record.get("reason") == "underrun"
                     and audio[0].time <= record.time <= audio[-1].time
                     for record in log.of_kind("audio_silence")):
        raise HarnessError("the audio sink ran dry")
    playing = False
    for event in log.of_kind("media_event", "player_state"):
        name = event.get("event")
        if name == "error":
            raise HarnessError("playback reported an error")
        if playing and (name in ("waiting", "stalled") or event.get("state") == "starved"):
            raise HarnessError(f"playback reported {name or 'starved'} after playing")
        if name == "playing":
            playing = True
    if not any(event.get("event") == "ended"
               and event.get("current_time_us") is not None
               and abs(event.get("current_time_us") - end_us) <= OUTPUT_TOLERANCE_US
               for event in events):
        raise HarnessError(f"playback did not end at {end_us} µs")

    kinds = ("audio_rendered",) if audio_only else ("audio_rendered", "video_presented")
    for kind in kinds:
        records = log.of_kind(kind)
        if not records:
            raise HarnessError(f"playback produced no {kind} records")
        check_sink_spans(records, kind)
        first = records[0].get("pts_us")
        last = records[-1].get("pts_us") + records[-1].get("duration_us")
        if abs(first) > OUTPUT_TOLERANCE_US or abs(last - end_us) > OUTPUT_TOLERANCE_US:
            raise HarnessError(
                f"{kind} covered {first}–{last} µs; expected 0–{end_us} µs")
        if boundary_us is not None and not first < boundary_us <= records[-1].get("pts_us"):
            raise HarnessError(f"{kind} did not present on both sides of {boundary_us} µs")
        for previous, following in zip(records, records[1:]):
            next_pts = following.get("pts_us")
            gap = next_pts - previous.get("pts_us") - previous.get("duration_us")
            if abs(gap) > BOUNDARY_TOLERANCE_US:
                raise HarnessError(f"{kind} jumped {gap} µs at {next_pts} µs")


def check_sink_spans(records, kind, *, max_wait_ns=MAX_OUTPUT_WAIT_NS):
    for record in records:
        duration = record.get("duration_us")
        if record.get("pts_us") is None or duration is None or duration <= 0:
            raise HarnessError(f"{kind} record lacks a timestamp or positive duration")
    for previous, following in zip(records, records[1:]):
        before = previous.get("pts_us")
        after = following.get("pts_us")
        if after <= before:
            raise HarnessError(f"{kind} timestamps did not advance at {after} µs")
        wait = following.time - previous.time
        if wait > max_wait_ns:
            raise HarnessError(f"{kind} stalled for {wait // 1_000_000} ms at {before} µs")


def live_boundaries(records, kind):
    if not records:
        raise HarnessError(f"live playback produced no {kind} records")
    check_sink_spans(records, kind)
    boundaries = set()
    for previous, following in zip(records, records[1:]):
        before = previous.get("pts_us")
        after = following.get("pts_us")
        boundary = (before // LIVE_PERIOD_US + 1) * LIVE_PERIOD_US
        gap = after - before - previous.get("duration_us")
        if boundary <= after:
            if abs(gap) > BOUNDARY_TOLERANCE_US or after >= boundary + LIVE_PERIOD_US:
                raise HarnessError(f"{kind} jumped {gap} µs across boundary {boundary} µs")
            boundaries.add(boundary)
        elif kind == "audio_rendered" and abs(gap) > BOUNDARY_TOLERANCE_US:
            raise HarnessError(f"{kind} jumped {gap} µs at {before} µs")
    return boundaries


def verify_live_playback(log):
    if log.of_kind("lost"):
        raise HarnessError("the playback log lost records")
    playing = False
    for record in log.of_kind("media_event", "player_state"):
        event = record.get("event")
        if event in ("error", "ended") or record.get("state") == "starved":
            raise HarnessError(f"live playback reported {event or 'starved'}")
        if playing and event in ("waiting", "stalled"):
            raise HarnessError(f"live playback reported {event} after playing")
        if event == "playing":
            playing = True
    if not playing:
        raise HarnessError("live playback did not start")
    audio = live_boundaries(log.of_kind("audio_rendered"), "audio_rendered")
    video = live_boundaries(log.of_kind("video_presented"), "video_presented")
    crossed = len(audio & video)
    if crossed < LIVE_BOUNDARIES:
        raise HarnessError(f"both sinks crossed {crossed} boundaries; expected {LIVE_BOUNDARIES}")
    return crossed


@contextlib.contextmanager
def run_directory(kept):
    if kept is not None:
        kept.mkdir(parents=True, exist_ok=True)
        for name in (LOG_NAME, PLAYER_OUTPUT_NAME, "scenario.json"):
            (kept / name).unlink(missing_ok=True)
        yield kept
        return
    with tempfile.TemporaryDirectory(prefix="lux-dash-") as directory:
        yield pathlib.Path(directory)


def play(options, source):
    with run_directory(options.output) as directory:
        log = directory / LOG_NAME
        output = directory / PLAYER_OUTPUT_NAME
        scenario = None
        timeout = PLAYER_TIMEOUT_SECONDS
        if options.live_periods:
            scenario = directory / "scenario.json"
            scenario.write_text(json.dumps({"schema": 1, "steps": [
                {"after": {"event": "loadedmetadata"}, "do": "play"},
                {"after": {"ms": LIVE_PLAYBACK_MS}, "do": "quit"},
            ]}), encoding="utf-8")
            timeout = LIVE_PLAYER_TIMEOUT_SECONDS
        elif options.remote:
            timeout += math.ceil(options.duration)
        command = player_command(options.player, log, scenario, (), source)
        try:
            failure = run_player(command, output, timeout)
            if failure:
                raise HarnessError(failure)
            playback_log = evidence.read_log(log.read_text(encoding="utf-8"))
            if options.live_periods:
                crossed = verify_live_playback(playback_log)
                print(f"Both sinks crossed {crossed} live DASH period boundaries without a stall")
            else:
                verify_playback(playback_log, round(options.duration * 1_000_000),
                                options.audio_only, options.boundary_us)
        except (HarnessError, evidence.EvidenceError, OSError):
            if output.is_file():
                with output.open(encoding="utf-8", errors="replace") as console:
                    sys.stderr.writelines(collections.deque(console, maxlen=40))
            if options.output is not None:
                print(f"the log and the player output are in {directory}", file=sys.stderr)
            raise


def main():
    parser = argparse.ArgumentParser(description="Verify that a DASH vector reaches the sinks.")
    parser.add_argument("assets")
    parser.add_argument("player")
    parser.add_argument("asset_id")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--duration", type=float)
    mode.add_argument("--live-periods", action="store_true")
    parser.add_argument("--remote", action="store_true")
    parser.add_argument("--boundary-us", type=int)
    parser.add_argument("--audio-only", action="store_true")
    parser.add_argument("--output", type=pathlib.Path)
    options = parser.parse_args()
    if options.live_periods and (options.remote or options.audio_only or options.boundary_us is not None):
        parser.error("--live-periods uses both sinks and starts at the live position")
    if options.duration is not None and (not math.isfinite(options.duration) or options.duration <= 0):
        parser.error("--duration must be a finite positive number")
    if options.boundary_us is not None and not 0 < options.boundary_us < options.duration * 1_000_000:
        parser.error("--boundary-us must be inside the presentation")
    try:
        if options.remote or options.live_periods:
            if os.environ.get("LUX_RUN_REMOTE_DASH_PLAYBACK") != "1":
                print("Set LUX_RUN_REMOTE_DASH_PLAYBACK=1 to play published DASH vectors")
                return 77
            location = subprocess.check_output(
                [sys.executable, options.assets, "path", "--ids", options.asset_id],
                text=True).strip()
            play(options, location)
        else:
            media = resolve_clip(options.assets, options.asset_id)
            with LoopbackServer(media.parent) as server:
                play(options, server.url(media.name))
    except (HarnessError, evidence.EvidenceError, OSError, subprocess.CalledProcessError) as error:
        print(f"{options.asset_id}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
