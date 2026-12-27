import argparse
import contextlib
import email.utils
import functools
import http.client
import http.server
import json
import os
import pathlib
import re
import sys
import threading

from live_acceptance import Case, CheckFailed, expect_exit, read_evidence, require, run_case
from live_frame_latency import clock_ns

UPSTREAM = "127.0.0.1:8888"
SEGMENT_US = 2_000_000
TARGET_MS = 1000
FIXTURE_PATH = (
    f"/livesim2/tsbd_30/utc_direct-head/ato_1.5/chunkdur_0.5/ltgt_{TARGET_MS}/"
    "testpic_2s/"
)
MANIFEST_PATH = FIXTURE_PATH + "Manifest.mpd"
CLOCK_PATH = "/static/time.txt"
VIDEO_PREFIX = "/V300/"
PLAY_MS = 20000
MIN_EARLY_SEGMENTS = 3
PIECE_BYTES = 64 * 1024


def fixture_resource(path):
    if path == MANIFEST_PATH:
        return MANIFEST_PATH, "application/dash+xml"
    if path == CLOCK_PATH:
        return CLOCK_PATH, "text/plain"
    for representation, media_type in (("A48", "audio/mp4"), ("V300", "video/mp4")):
        prefix = f"{FIXTURE_PATH}{representation}/"
        if path == prefix + "init.mp4":
            return prefix + "init.mp4", media_type
        if path.startswith(prefix):
            match = re.fullmatch(r"(0|[1-9][0-9]{0,18})\.m4s", path[len(prefix):])
            if match:
                return f"{prefix}{int(match[1])}.m4s", media_type
    return None


def origin_date(value):
    if value is None or len(value) != 29:
        return None
    try:
        canonical = email.utils.format_datetime(email.utils.parsedate_to_datetime(value),
                                                usegmt=True)
    except (ValueError, OverflowError):
        return None
    return canonical if canonical == value else None


class RecordingProxy(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    timeout = 10

    def __init__(self, *args, upstream, deliveries, **kwargs):
        self.upstream = upstream
        self.deliveries = deliveries
        super().__init__(*args, **kwargs)

    def log_message(self, format, *args):
        pass

    def do_GET(self):
        self.forward(send_body=True)

    def do_HEAD(self):
        self.forward(send_body=False)

    def forward(self, send_body):
        resource = fixture_resource(self.path)
        if resource is None:
            self.send_error(404)
            return
        path, media_type = resource
        start_ns = clock_ns()
        connection = http.client.HTTPConnection(self.upstream, timeout=10)
        try:
            connection.request("GET" if send_body else "HEAD", path)
            response = connection.getresponse()
            self.send_response_only(response.status)
            self.send_header("Connection", "close")
            date = origin_date(response.getheader("Date"))
            if date:
                self.send_header("Date", date)
            if response.status == 200:
                self.send_header("Content-Type", media_type)
            has_body = send_body and response.status >= 200 and response.status not in (204, 304)
            if has_body:
                self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            first_byte_ns = None
            last_piece_ns = None
            size = 0
            while has_body:
                piece = response.read1(PIECE_BYTES)
                if not piece:
                    if response.length:
                        self.close_connection = True
                        return
                    self.wfile.write(b"0\r\n\r\n")
                    break
                last_piece_ns = clock_ns()
                if first_byte_ns is None:
                    first_byte_ns = last_piece_ns
                size += len(piece)
                self.wfile.write(f"{len(piece):x}\r\n".encode() + piece + b"\r\n")
                self.wfile.flush()
            self.deliveries.append({
                "path": path, "method": self.command,
                "status": response.status, "start_ns": start_ns,
                "first_byte_ns": first_byte_ns, "last_piece_ns": last_piece_ns,
                "end_ns": clock_ns(), "bytes": size})
        except (http.client.HTTPException, OSError):
            self.close_connection = True
        finally:
            connection.close()


class RecordingServer(http.server.ThreadingHTTPServer):
    daemon_threads = False


@contextlib.contextmanager
def recording_origin(directory, upstream=UPSTREAM):
    deliveries = []
    handler = functools.partial(RecordingProxy, upstream=upstream, deliveries=deliveries)
    try:
        with RecordingServer(("127.0.0.1", 0), handler) as server:
            thread = threading.Thread(target=server.serve_forever)
            thread.start()
            try:
                yield f"http://127.0.0.1:{server.server_port}", deliveries
            finally:
                server.shutdown()
                thread.join()
    finally:
        (directory / "origin.jsonl").write_text(
            "".join(json.dumps(delivery) + "\n" for delivery in deliveries),
            encoding="utf-8")


def segment_number(path, prefix=VIDEO_PREFIX):
    _, found, rest = path.rpartition(prefix)
    if not found or not rest.endswith(".m4s"):
        return None
    number = rest.removesuffix(".m4s")
    return int(number) if number.isdecimal() else None


def segment_windows(deliveries, prefix=VIDEO_PREFIX):
    windows = {}
    for delivery in deliveries:
        number = segment_number(delivery["path"], prefix)
        if number is None or delivery["method"] != "GET" or delivery["status"] != 200:
            continue
        if delivery["first_byte_ns"] is not None:
            windows.setdefault(number, (delivery["first_byte_ns"], delivery["last_piece_ns"]))
    return windows


def first_presented(records, segment_us=SEGMENT_US):
    shown = {}
    for record in records:
        if record.get("kind") != "video_presented":
            continue
        pts, presented = record.get("pts_us"), record.get("t")
        if type(pts) is not int or type(presented) is not int:
            continue
        shown.setdefault(pts // segment_us, presented)
    return shown


def check_early_presentation(deliveries, records, segment_us=SEGMENT_US,
                             minimum=MIN_EARLY_SEGMENTS):
    windows = segment_windows(deliveries)
    require(windows, "no video segment was delivered")
    shown = first_presented(records, segment_us)
    require(shown, "no video frame was presented")
    both = sorted(set(windows) & set(shown))
    require(both, f"presented frames fall in segments {min(shown)} to {max(shown)}, but the "
                  f"requested segments are {min(windows)} to {max(windows)}")
    margins = {number: (windows[number][1] - shown[number]) / 1e6 for number in both}
    early = [number for number in both if windows[number][0] <= shown[number] < windows[number][1]]
    summary = ", ".join(f"{number}: {margins[number]:.0f} ms" for number in both[:8])
    require(len(early) >= minimum,
            f"only {len(early)} of {len(both)} segments showed their first frame during "
            f"payload delivery (needed {minimum}); time from first frame to final piece: {summary}")
    return early


def run(lux_cli, directory, upstream=UPSTREAM):
    directory.mkdir(parents=True, exist_ok=True)
    with recording_origin(directory, upstream) as (base, deliveries):
        case = Case(
            name="dash-chunked-early-frames", url=f"{base}{MANIFEST_PATH}", timeout_s=60,
            steps=[{"do": "play"}, {"after": {"ms": PLAY_MS}, "do": "quit"}],
            settings={"decode.prefer_hardware": "never", "buffer.start_threshold_ms": "500",
                      "live.clock_sync.source": "device",
                      "live.low_latency.enabled": "true"},
            check=lambda result, _records: expect_exit(result, 0))
        outcome = run_case(lux_cli, case, directory)
        require(outcome["passed"], outcome.get("reason", "live playback failed"))
    records = read_evidence((directory / "evidence.jsonl").read_text(encoding="utf-8"))
    return check_early_presentation(list(deliveries), records)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Check that chunked LL-DASH frames are shown before their segment ends.")
    parser.add_argument("lux_cli")
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--upstream", default=UPSTREAM, help="host:port of livesim2")
    args = parser.parse_args(argv)
    try:
        early = run(args.lux_cli, args.output, args.upstream)
    except (CheckFailed, OSError, ValueError) as error:
        message = f"Chunked LL-DASH: {error}"
        print(f"::error::{message}" if os.environ.get("GITHUB_ACTIONS") else message,
              file=sys.stderr)
        return 1
    print(f"{len(early)} segments showed their first frame before the request ended")
    return 0


if __name__ == "__main__":
    sys.exit(main())
