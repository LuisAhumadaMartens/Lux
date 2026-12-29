import argparse
import collections
import http.client
import functools
import http.server
import json
import os
import pathlib
import re
import sys
import threading
import time
import urllib.parse
import urllib.request

from dash_playback import check_sink_spans, run_directory
from evidence_playback import LOG_NAME, PLAYER_OUTPUT_NAME, HarnessError, evidence, player_command, run_player
from remote_quality_switch import DASH, apple, assets, manifest

STOP_US = 40_000_000
MAX_SINK_GAP_NS = 200_000_000
SLOW_FIRST = 6
FAST_RETURN = 14
FAST_BPS = 16_000_000
SLOW_BPS = 2_350_000
VIDEO = re.compile(r"BBB_720_[124]M_video_([1-9][0-9]*)\.mp4")
MEDIA = re.compile(r"BBB_(?:720_[124]M_video|32k)_(?:[1-9][0-9]*|init)\.mp4")
SETTINGS = (
    "abr.enabled=true",
    "abr.default_bandwidth_bps=8000000",
    "abr.switch_buffer_ms=4500",
    "abr.ll.estimator=request",
    "buffer.forward_goal_ms=8000",
    "buffer.start_threshold_ms=3500",
)


def video_rate(name):
    match = VIDEO.fullmatch(name)
    if not match:
        return None
    return SLOW_BPS if SLOW_FIRST <= int(match[1]) < FAST_RETURN else FAST_BPS


class VectorHandler(http.server.BaseHTTPRequestHandler):
    def __init__(self, *args, source, report, **kwargs):
        self.source = source
        self.report = report
        super().__init__(*args, **kwargs)

    def log_message(self, format, *arguments):
        pass

    def do_GET(self):
        manifest_name = urllib.parse.urlsplit(self.source).path.rsplit("/", 1)[-1]
        name = self.path.removeprefix("/")
        if name != manifest_name and not MEDIA.fullmatch(name):
            self.send_error(404)
            return
        upstream = self.source if name == manifest_name else urllib.parse.urljoin(self.source, name)
        started = time.monotonic()
        rate = video_rate(name)
        sent = 0
        failure = None
        try:
            response = urllib.request.urlopen(upstream, timeout=15)
        except OSError as error:
            self.send_error(502)
            failure = str(error)
        else:
            try:
                with response:
                    self.send_response(200)
                    for header in ("Content-Type", "Content-Length"):
                        if header in response.headers:
                            self.send_header(header, response.headers[header])
                    self.end_headers()
                    transfer = time.monotonic()
                    while chunk := response.read(8192):
                        if rate is not None:
                            delay = transfer + (sent + len(chunk)) * 8 / rate - time.monotonic()
                            if delay > 0:
                                time.sleep(delay)
                        self.wfile.write(chunk)
                        sent += len(chunk)
            except (OSError, http.client.HTTPException) as error:
                failure = str(error)
        self.report(dict(resource=name, rate_bps=rate, sent_bytes=sent,
                         elapsed_ms=round((time.monotonic() - started) * 1000), error=failure))


def run_shaped(source, command, console, transfers):
    lock = threading.Lock()
    with transfers.open("w", encoding="utf-8") as trace:
        def report(record):
            with lock:
                print(json.dumps(record), file=trace, flush=True)

        handler = functools.partial(VectorHandler, source=source, report=report)
        with http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
            server.daemon_threads = False
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                name = urllib.parse.urlsplit(source).path.rsplit("/", 1)[-1]
                address = f"http://127.0.0.1:{server.server_port}/{name}"
                return run_player(command(address), console, 90)
            finally:
                server.shutdown()
                thread.join()


def check_output(log):
    if log.of_kind("lost", "seek", "video_dropped"):
        raise HarnessError("the run lost evidence, sought or dropped video")
    playing_since = None
    for event in log.of_kind("media_event", "player_state"):
        name = event.get("event")
        if name in ("error", "seeking") or (playing_since is not None and (
                name in ("waiting", "stalled") or event.get("state") == "starved")):
            raise HarnessError(f"playback reported {name or 'starved'}")
        if name == "playing" and playing_since is None:
            playing_since = event.time
    if playing_since is None:
        raise HarnessError("playback did not start")

    video = log.of_kind("video_presented")
    audio = log.of_kind("audio_rendered")
    for records, kind in ((video, "video_presented"), (audio, "audio_rendered")):
        active = [record for record in records if record.time >= playing_since]
        check_sink_spans(active, kind, max_wait_ns=MAX_SINK_GAP_NS)
        if (not active or active[0].time - playing_since > MAX_SINK_GAP_NS or
                records[0].get("pts_us") is None or abs(records[0].get("pts_us")) > 50_000 or
                active[-1].get("pts_us") + active[-1].get("duration_us") < STOP_US - 100_000):
            raise HarnessError(f"{kind} did not cover the playback window")
    for previous, following in zip(audio, audio[1:]):
        gap = following.get("pts_us") - previous.get("pts_us") - previous.get("duration_us")
        if abs(gap) > 1:
            raise HarnessError(f"rendered audio jumped {gap} µs at {following.get('pts_us')} µs")
    if log.of_kind("audio_skipped"):
        raise HarnessError("the audio sink skipped frames")
    output_end = max(audio[-1].time, video[-1].time)
    if any(playing_since <= event.time <= output_end and event.get("reason") == "underrun"
           for event in log.of_kind("audio_silence")):
        raise HarnessError("the audio sink ran dry")

    renditions = log.of_kind("rendition")
    changes = []
    for index, frame in enumerate(video):
        pts = frame.get("pts_us")
        expected = round(index * 1_000_000 / 24)
        if pts is None or abs(pts - expected) > 1:
            raise HarnessError(f"frame {index} was presented at {pts} µs, expected {expected} µs")
        rendition = apple.presented_rendition(frame, renditions)
        if rendition not in (0, 1, 2):
            raise HarnessError(f"frame {index} has no ladder rendition at {pts} µs")
        if not changes or rendition != changes[-1][1]:
            if index % 48:
                raise HarnessError(f"rendition changed inside a segment at frame {index}")
            changes.append((pts, rendition))
    slow_start = (SLOW_FIRST - 1) * 2_000_000
    fast_return = (FAST_RETURN - 1) * 2_000_000
    if (changes[0] != (0, 2) or
            not any(slow_start < pts < fast_return and rank == 0 for pts, rank in changes) or
            not any(pts > fast_return and rank == 2 for pts, rank in changes)):
        raise HarnessError(f"expected a high–low–high switch under the bandwidth profile, got {changes}")
    return changes


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("player", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    options = parser.parse_args()
    if os.environ.get("LUX_RUN_REMOTE_DASH_PLAYBACK") != "1":
        return assets.UNAVAILABLE
    try:
        entry, = manifest.select(manifest.load()["entries"], ids=(DASH,), kinds=("remote",))
        source, = entry["urls"]
        with run_directory(options.output) as directory:
            log = directory / LOG_NAME
            console = directory / PLAYER_OUTPUT_NAME
            scenario = directory / "scenario.json"
            scenario.write_text(json.dumps({"schema": 1, "steps": [
                {"do": "play"}, {"after": {"position_us": STOP_US}, "do": "quit"},
            ]}), encoding="utf-8")
            failure = run_shaped(
                source, lambda address: player_command(options.player, log, scenario, SETTINGS, address),
                console, directory / "transfers.jsonl")
            if failure:
                with console.open(encoding="utf-8", errors="replace") as output:
                    sys.stderr.writelines(collections.deque(output, maxlen=25))
                raise HarnessError(failure)
            playback = evidence.read_log(log.read_text(encoding="utf-8"))
            changes = check_output(playback)
            print(f"{len(playback.of_kind('video_presented'))} video frames, "
                  f"{len(playback.of_kind('audio_rendered'))} audio spans, presented renditions {changes}")
    except (HarnessError, assets.AssetError, evidence.EvidenceError, manifest.ManifestError, OSError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
