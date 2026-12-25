import argparse
import contextlib
import functools
import http.server
import json
import pathlib
import socket
import ssl
import statistics
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request

from live_acceptance import (Case, CheckFailed, check_rtmp_play, expect_exit, media_events,
                             read_evidence, require, run_case)

WIDTH = 320
HEIGHT = 192
FPS = 30
STREAM = 42
SEGMENT_SECONDS = 2
PLAY_SECONDS = 12
UDP_PLAY_SECONDS = 24
RTMP_PLAY_SECONDS = 20
RTMP_LATENCY_URL = "rtmp://127.0.0.1:1935/live/frame-latency"
LL_HLS_PUBLISH_URL = "rtmp://127.0.0.1:1937/live/frame-latency"
LL_HLS_LATENCY_URL = "https://127.0.0.1:8890/live/frame-latency/index.m3u8"
LL_HLS_PLAY_SECONDS = 20
LL_HLS_MAX_TARGET_US = 2 * SEGMENT_SECONDS * 1_000_000
MIN_PRESENTED_FRAMES = FPS * (PLAY_SECONDS - 4)
MAX_LATENCY_NS = 20_000_000_000


def clock_ns():
    if sys.platform == "darwin":
        return time.clock_gettime_ns(time.CLOCK_MONOTONIC_RAW)
    return time.monotonic_ns()


def stamped_frame(number):
    word = 0x80000000 | (STREAM << 24) | number
    cell_width, cell_height = WIDTH // 16, HEIGHT // 16
    background = bytes([96]) * (WIDTH // 2)
    luma = bytearray()
    for row in range(8):
        levels = []
        for column in range(8):
            index = row * 8 + column
            bit = (word >> (31 - index % 32)) & 1
            light = bit ^ (index >= 32)
            levels.append(bytes([235 if light else 16]) * cell_width)
        luma.extend((b"".join(levels) + background) * cell_height)
    luma.extend(background * HEIGHT)
    return luma + bytes([128]) * (WIDTH * HEIGHT // 2)


def frame_latencies(records, source_times):
    result = []
    previous_frame = -1
    previous_time = -1
    for record in records:
        kind = record.get("kind")
        require(kind != "lost", "playback evidence lost records")
        if kind != "video_presented":
            continue
        frame = record.get("frame")
        presented = record.get("t")
        require(record.get("stream") == STREAM and type(frame) is int
                and frame in source_times, f"presented frame has no source stamp: {record}")
        require(frame > previous_frame and type(presented) is int and presented > previous_time,
                f"presented frame {frame} or its timestamp is out of order")
        injected = source_times[frame]
        latency = presented - injected
        require(0 <= latency <= MAX_LATENCY_NS,
                f"frame {frame} has an implausible age of {latency / 1e9:.3f} s")
        result.append({"frame": frame, "source_ns": injected, "presentation_ns": presented,
                       "latency_ns": latency})
        previous_frame, previous_time = frame, presented
    require(len(result) >= MIN_PRESENTED_FRAMES,
            f"expected at least {MIN_PRESENTED_FRAMES} measured frames, found {len(result)}")
    return result


def encoder_command(output):
    return [
        "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error",
        "-f", "rawvideo", "-pixel_format", "yuv420p", "-video_size", f"{WIDTH}x{HEIGHT}",
        "-framerate", str(FPS), "-i", "pipe:0",
        "-f", "lavfi", "-i", "sine=frequency=1000:sample_rate=48000",
        "-map", "0:v", "-map", "1:a", "-c:v", "libx264", "-threads:v", "1",
        "-preset", "ultrafast", "-tune", "zerolatency", "-g", str(FPS * SEGMENT_SECONDS),
        "-sc_threshold", "0", "-c:a", "aac", "-shortest", *output,
    ]


def publish_frames(pipe, source_log, stop):
    start = time.monotonic_ns()
    try:
        for number in range(1 << 24):
            frame = stamped_frame(number)
            due = start + number * 1_000_000_000 // FPS
            if stop.wait(max(0, due - time.monotonic_ns()) / 1e9):
                break
            injected = clock_ns()
            pending = memoryview(frame)
            while pending:
                pending = pending[pipe.write(pending):]
            source_log.write(json.dumps({"frame": number, "source_ns": injected}) + "\n")
    except BrokenPipeError:
        return


class MediaHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *_):
        pass


@contextlib.contextmanager
def live_encoder(directory, output):
    stop = threading.Event()
    with (directory / "encoder.log").open("wb") as stderr, \
            (directory / "source.jsonl").open("w", encoding="utf-8") as source_log, \
            subprocess.Popen(encoder_command(output), stdin=subprocess.PIPE,
                             stderr=stderr, bufsize=0) as encoder:
        publisher = threading.Thread(target=publish_frames,
                                     args=(encoder.stdin, source_log, stop))
        publisher.start()
        try:
            yield encoder, stop
            require(encoder.poll() is None and publisher.is_alive(),
                    "FFmpeg stopped publishing during playback")
        finally:
            stop.set()
            if encoder.poll() is None:
                encoder.kill()
            publisher.join()


@contextlib.contextmanager
def serve_hls(directory, media_directory):
    playlist = media_directory / "live.m3u8"
    output = ["-f", "hls", "-hls_time", str(SEGMENT_SECONDS), "-hls_list_size", "7",
              "-hls_flags", "temp_file+delete_segments+omit_endlist", str(playlist)]
    handler = functools.partial(MediaHandler, directory=media_directory)
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler) as server, \
            live_encoder(directory, output) as (encoder, stop):
        server_thread = threading.Thread(target=server.serve_forever)
        server_thread.start()
        try:
            deadline = time.monotonic() + 20
            while encoder.poll() is None and time.monotonic() < deadline:
                if playlist.exists() and playlist.read_text(encoding="utf-8").count("#EXTINF:") >= 4:
                    yield f"http://127.0.0.1:{server.server_port}/{playlist.name}"
                    return
                stop.wait(0.05)
            raise CheckFailed("FFmpeg did not publish four live segments within 20 s")
        finally:
            server.shutdown()
            server_thread.join()


@contextlib.contextmanager
def hls_origin(directory, _ca_bundle=None):
    with tempfile.TemporaryDirectory(prefix="lux-live-") as media_directory, \
            serve_hls(directory, pathlib.Path(media_directory)) as url:
        yield url


@contextlib.contextmanager
def udp_origin(directory, _ca_bundle=None):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    output = ["-f", "mpegts", "-flush_packets", "1",
              f"udp://127.0.0.1:{port}?pkt_size=1316"]
    with live_encoder(directory, output):
        yield f"udp://@127.0.0.1:{port}"


def rtmp_has_output(progress):
    try:
        lines = progress.read_text(encoding="utf-8").splitlines()
    except FileNotFoundError:
        return False
    for line in lines:
        key, _, value = line.partition("=")
        value = value.strip()
        if key == "frame" and value.isdecimal() and int(value) > 0:
            return True
    return False


@contextlib.contextmanager
def rtmp_publisher(directory, url):
    progress = directory / "encoder-progress.txt"
    progress.unlink(missing_ok=True)
    output = ["-progress", str(progress), "-f", "flv", "-flvflags", "no_duration_filesize",
              "-flush_packets", "1", url]
    with live_encoder(directory, output) as (encoder, stop):
        deadline = time.monotonic() + 10
        while encoder.poll() is None and time.monotonic() < deadline:
            if rtmp_has_output(progress):
                yield stop
                return
            stop.wait(0.05)
        raise CheckFailed(f"FFmpeg did not start publishing to {url}; see encoder.log")


@contextlib.contextmanager
def rtmp_origin(directory, _ca_bundle=None):
    with rtmp_publisher(directory, RTMP_LATENCY_URL):
        yield RTMP_LATENCY_URL


def wait_for_playlist(url, ca_bundle, stop):
    context = ssl.create_default_context(cafile=ca_bundle)
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        try:
            with urllib.request.urlopen(url, context=context, timeout=10) as response:
                if response.read().startswith(b"#EXTM3U"):
                    return
        except OSError:
            pass
        stop.wait(0.1)
    raise CheckFailed(f"no playlist at {url} within 20 s")


@contextlib.contextmanager
def ll_hls_origin(directory, ca_bundle=None):
    with rtmp_publisher(directory, LL_HLS_PUBLISH_URL) as stop:
        wait_for_playlist(LL_HLS_LATENCY_URL, ca_bundle, stop)
        yield LL_HLS_LATENCY_URL


def check_live_playback(result, records):
    expect_exit(result, 0)
    require(any(record.get("kind") == "live" and record.get("trigger") == "playing"
                for record in records), "playback did not start on a live presentation")


def check_low_latency_playback(result, records):
    check_live_playback(result, records)
    playing = media_events(records, "playing")
    require(playing, "low-latency playback did not reach playing")
    stalls = [index for index in media_events(records, "waiting") if index > playing[0]]
    require(not stalls, f"low-latency playback stalled {len(stalls)} times after it started")
    targets = [record["target_latency_us"] for record in records
               if record.get("kind") == "live" and record.get("target_latency_us") is not None]
    require(targets, "low-latency playback reported no target latency")
    require(max(targets) <= LL_HLS_MAX_TARGET_US,
            f"the target latency reached {max(targets) / 1e6:.3f} s, so playback was not low latency")


def check_udp_playback(result, records):
    expect_exit(result, 0)
    require(media_events(records, "playing"), "UDP playback did not reach playing")


def check_rtmp_playback(result, records):
    expect_exit(result, 0)
    check_rtmp_play(records)


PROTOCOLS = {
    "hls": (hls_origin, PLAY_SECONDS + 1, check_live_playback),
    "udp": (udp_origin, UDP_PLAY_SECONDS, check_udp_playback),
    "rtmp": (rtmp_origin, RTMP_PLAY_SECONDS, check_rtmp_playback),
    "ll-hls": (ll_hls_origin, LL_HLS_PLAY_SECONDS, check_low_latency_playback),
}


def run(lux_cli, directory, protocol="hls", ca_bundle=None):
    directory.mkdir(parents=True, exist_ok=True)
    report = directory / "latency.json"
    report.unlink(missing_ok=True)
    origin, play_seconds, check_playback = PROTOCOLS[protocol]
    low_latency = "true" if protocol == "ll-hls" else "false"
    with origin(directory, ca_bundle) as url:
        case = Case(
            name=f"{protocol}-frame-latency", url=url, timeout_s=30,
            steps=[{"do": "play"},
                   {"after": {"ms": play_seconds * 1000}, "do": "quit"}],
            settings={"decode.prefer_hardware": "never",
                      "live.low_latency.enabled": low_latency,
                      "live.catchup.min_rate_percent": "100",
                      "live.catchup.max_rate_percent": "100"},
            check=check_playback,
            arguments=["--ca-bundle", str(ca_bundle)] if ca_bundle else [],
        )
        outcome = run_case(lux_cli, case, directory)
        require(outcome["passed"], outcome.get("reason", "live playback failed"))
    source = read_evidence((directory / "source.jsonl").read_text(encoding="utf-8"))
    source_times = {record["frame"]: record["source_ns"] for record in source}
    records = read_evidence((directory / "evidence.jsonl").read_text(encoding="utf-8"))
    samples = frame_latencies(records, source_times)
    ages = [sample["latency_ns"] for sample in samples]
    report.write_text(json.dumps({
        "protocol": protocol,
        "clock": "host monotonic",
        "endpoint": "headless video sink",
        "median_ns": statistics.median(ages),
        "max_ns": max(ages),
        "frames": samples,
    }, indent=2) + "\n", encoding="utf-8")
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(description="Measure desktop live frame latency.")
    parser.add_argument("lux_cli")
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--protocol", choices=PROTOCOLS, default="hls")
    parser.add_argument("--ca-bundle", type=pathlib.Path,
                        help="certificate that signs the low-latency HLS origin")
    args = parser.parse_args(argv)
    try:
        print(run(args.lux_cli, args.output, args.protocol, args.ca_bundle))
    except (CheckFailed, OSError, ValueError) as error:
        print(f"Live {args.protocol.upper()} latency: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
