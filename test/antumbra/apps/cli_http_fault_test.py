import http.server
import pathlib
import shutil
import socket
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import time


SEGMENTS = tuple(f"abr_ts_baseline_160x90_{index}.ts" for index in range(4))
SEGMENT_SECONDS = 2
PROGRESSIVE = "progressive_faststart.mp4"
NETWORK_ERROR_EXIT = 12
SOURCE_NOT_SUPPORTED_EXIT = 14
RUN_TIMEOUT_SECONDS = 90
FAST_RETRY = (
    "--set", "network.retry.initial_backoff_ms=50",
    "--set", "network.retry.max_backoff_ms=200",
)
ROOMY_RETRY = (
    "--set", "network.retry.initial_backoff_ms=50",
    "--set", "network.retry.max_backoff_ms=2000",
)
SHORT_TIMEOUTS = FAST_RETRY + (
    "--set", "network.http.connect_timeout_ms=1000",
    "--set", "network.http.read_timeout_ms=1000",
)
STALL_SECONDS = 60


class Fault:
    def __init__(self, kind, status=0, retry_after=None):
        self.kind = kind
        self.status = status
        self.retry_after = retry_after


def status(code, retry_after=None):
    return Fault("status", status=code, retry_after=retry_after)


def reset():
    return Fault("reset")


def truncate():
    return Fault("truncate")


def slice_body():
    return Fault("slice")


def hang_up():
    return Fault("hang_up")


def short_length():
    return Fault("short_length")


def stall():
    return Fault("stall")


def stall_midway():
    return Fault("stall_midway")


class FaultHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        return

    def handle(self):
        try:
            super().handle()
        except (ConnectionError, TimeoutError):
            pass

    def do_HEAD(self):
        self._serve(False)

    def do_GET(self):
        self._serve(True)

    def _serve(self, with_body):
        server = self.server
        path = self.path.split("?", 1)[0]
        served = {
            entry.name: entry
            for entry in pathlib.Path(server.root).iterdir()
            if entry.is_file()
        }
        file = served.get(path.lstrip("/"))
        fault = None
        if with_body:
            fault = server.next_fault(path)
        if fault is not None and fault.kind == "status":
            self._reply_status(fault.status, fault.retry_after)
            return
        if fault is not None and fault.kind == "hang_up":
            self.close_connection = True
            return
        if file is None:
            self._reply_status(404)
            return
        content = file.read_bytes()
        start, end, code = 0, len(content) - 1, 200
        requested = self.headers.get("Range")
        if requested is not None:
            unit, _, value = requested.partition("=")
            first, _, last = value.partition("-")
            if unit != "bytes" or not first.isdigit():
                self._reply_status(416)
                return
            start = int(first)
            end = min(int(last), end) if last.isdigit() else end
            if start > end:
                self._reply_status(416)
                return
            code = 206
        body = content[start:end + 1]
        self.send_response(code)
        if code == 206:
            self.send_header("Content-Range", f"bytes {start}-{end}/{len(content)}")
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Accept-Ranges", "bytes")
        declared = len(body)
        if fault is not None and fault.kind == "short_length":
            declared = len(body) // 2
            self.close_connection = True
        self.send_header("Content-Length", str(declared))
        self.end_headers()
        if not with_body:
            return
        if fault is None or fault.kind == "short_length":
            self.wfile.write(body)
        elif fault.kind in ("stall", "stall_midway"):
            if fault.kind == "stall_midway":
                self.wfile.write(body[:len(body) // 2])
            self.wfile.flush()
            server.released.wait(STALL_SECONDS)
            self.close_connection = True
        elif fault.kind == "truncate":
            self.wfile.write(body[:len(body) // 2])
            self.wfile.flush()
            self.close_connection = True
        elif fault.kind == "reset":
            self.wfile.write(body[:len(body) // 2])
            self.wfile.flush()
            self.connection.setsockopt(
                socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            self.close_connection = True
            self.connection.close()
        elif fault.kind == "slice":
            for offset in range(0, len(body), 1024):
                self.wfile.write(body[offset:offset + 1024])
                self.wfile.flush()
                time.sleep(0.002)

    def _reply_status(self, code, retry_after=None):
        message = b"fault"
        self.send_response(code)
        if retry_after is not None:
            self.send_header("Retry-After", str(retry_after))
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(message)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(message)


class FaultServer(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, root, faults):
        super().__init__(("127.0.0.1", 0), FaultHandler)
        self.root = root
        self.plan = {path: list(items) for path, items in faults.items()}
        self.requests = []
        self.released = threading.Event()
        self._lock = threading.Lock()
        self._thread = threading.Thread(target=self.serve_forever)

    def server_bind(self):
        socketserver.TCPServer.server_bind(self)
        self.server_name, self.server_port = self.server_address[:2]

    def __enter__(self):
        self._thread.start()
        return self

    def __exit__(self, *exception):
        self.released.set()
        self.shutdown()
        self.server_close()
        self._thread.join()

    def next_fault(self, path):
        with self._lock:
            self.requests.append(path)
            queue = self.plan.get(path)
            if queue:
                return queue.pop(0)
            return None

    def request_counts(self):
        with self._lock:
            return {path: self.requests.count(path) for path in set(self.requests)}

    def url(self, name):
        return f"http://127.0.0.1:{self.server_port}/{name}"


def write_hls(root, fixtures):
    for name in SEGMENTS:
        shutil.copyfile(fixtures / name, root / name)
    entries = "".join(f"#EXTINF:{SEGMENT_SECONDS},\n{name}\n" for name in SEGMENTS)
    (root / "index.m3u8").write_text(
        f"#EXTM3U\n#EXT-X-TARGETDURATION:{SEGMENT_SECONDS}\n{entries}#EXT-X-ENDLIST\n",
        encoding="utf-8")


def write_progressive(root, fixtures):
    shutil.copyfile(fixtures / PROGRESSIVE, root / PROGRESSIVE)


def write_dash(root, fixtures):
    del fixtures
    (root / MPD_NAME).write_text(
        "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\" "
        "mediaPresentationDuration=\"PT4S\" minBufferTime=\"PT1S\" "
        "profiles=\"urn:mpeg:dash:profile:isoff-on-demand:2011\"/>\n",
        encoding="utf-8")


class Scenario:
    def __init__(self, name, build, faults, options=(), source="index.m3u8",
                 outcome="recovers", exit_code=0, lux_code=None, requests=None,
                 least=None, url=None):
        self.name = name
        self.build = build
        self.faults = faults
        self.options = options
        self.source = source
        self.outcome = outcome
        self.exit_code = exit_code
        self.lux_code = lux_code
        self.requests = requests or {}
        self.least = least or {}
        self.url = url


SEGMENT_ONE = f"/{SEGMENTS[1]}"
SEGMENT_THREE = f"/{SEGMENTS[3]}"
PLAYLIST = "/index.m3u8"
MPD_NAME = "manifest.mpd"
MPD = f"/{MPD_NAME}"
MOVIE = f"/{PROGRESSIVE}"
PERMANENT = 20


def recovers(name, build, faults, least, **keywords):
    return Scenario(name, build, faults, FAST_RETRY, least=least, **keywords)


def fails(name, build, faults, exit_code, lux_code, **keywords):
    return Scenario(name, build, faults, FAST_RETRY, outcome="fails",
                    exit_code=exit_code, lux_code=lux_code, **keywords)


def settles(name, build, faults, **keywords):
    return Scenario(name, build, faults, FAST_RETRY, outcome="settles", **keywords)


SCENARIOS = {scenario.name: scenario for scenario in (
    recovers("hls-segment-503", write_hls,
             {SEGMENT_ONE: [status(503), status(503)]}, {SEGMENT_ONE: 3}),
    recovers("hls-segment-500", write_hls,
             {SEGMENT_THREE: [status(500)]}, {SEGMENT_THREE: 2}),
    recovers("hls-segment-425", write_hls,
             {SEGMENT_ONE: [status(425), status(425)]}, {SEGMENT_ONE: 3}),
    Scenario("hls-segment-429-retry-after", write_hls,
             {SEGMENT_ONE: [status(429, retry_after=1)]}, ROOMY_RETRY,
             least={SEGMENT_ONE: 2}),
    recovers("hls-segment-reset-peer", write_hls,
             {SEGMENT_ONE: [reset()]}, {SEGMENT_ONE: 2}),
    recovers("hls-segment-truncated-body", write_hls,
             {SEGMENT_ONE: [truncate()]}, {SEGMENT_ONE: 2}),
    recovers("hls-segment-hang-up", write_hls,
             {SEGMENT_THREE: [hang_up()]}, {SEGMENT_THREE: 2}),
    recovers("hls-sliced-bodies", write_hls,
             {f"/{name}": [slice_body()] for name in SEGMENTS}, {}),
    settles("hls-segment-short-content-length", write_hls,
            {SEGMENT_ONE: [short_length()]}),
    fails("hls-segment-404", write_hls,
          {SEGMENT_ONE: [status(404)] * PERMANENT}, NETWORK_ERROR_EXIT,
          "LUX-1003", requests={SEGMENT_ONE: 1}),
    fails("hls-segment-410", write_hls,
          {SEGMENT_ONE: [status(410)] * PERMANENT}, NETWORK_ERROR_EXIT,
          "LUX-1003", requests={SEGMENT_ONE: 1}),
    fails("hls-segment-429-long-retry-after", write_hls,
          {SEGMENT_ONE: [status(429, retry_after=3600)] * PERMANENT},
          NETWORK_ERROR_EXIT, "LUX-1003", requests={SEGMENT_ONE: 1}),
    fails("hls-segment-permanent-503", write_hls,
          {SEGMENT_ONE: [status(503)] * PERMANENT}, NETWORK_ERROR_EXIT,
          "LUX-1003", least={SEGMENT_ONE: 2}),
    fails("hls-segment-permanent-reset", write_hls,
          {SEGMENT_ONE: [reset()] * PERMANENT}, NETWORK_ERROR_EXIT,
          "LUX-1003", least={SEGMENT_ONE: 2}),
    fails("hls-playlist-404", write_hls,
          {PLAYLIST: [status(404)] * PERMANENT}, NETWORK_ERROR_EXIT,
          "LUX-1003", requests={PLAYLIST: 1}),
    fails("hls-playlist-410", write_hls,
          {PLAYLIST: [status(410)] * PERMANENT}, NETWORK_ERROR_EXIT,
          "LUX-1003", requests={PLAYLIST: 1}),
    fails("dash-mpd-404", write_dash,
          {MPD: [status(404)] * PERMANENT}, NETWORK_ERROR_EXIT,
          "LUX-1003", source=MPD_NAME, requests={MPD: 1}),
    fails("dash-mpd-410", write_dash,
          {MPD: [status(410)] * PERMANENT}, NETWORK_ERROR_EXIT,
          "LUX-1003", source=MPD_NAME, requests={MPD: 1}),
    recovers("hls-playlist-502", write_hls, {PLAYLIST: [status(502)]},
             {PLAYLIST: 2}),
    recovers("hls-playlist-hang-up", write_hls, {PLAYLIST: [hang_up()]},
             {PLAYLIST: 2}),
    fails("progressive-404", write_progressive,
          {MOVIE: [status(404)] * PERMANENT}, SOURCE_NOT_SUPPORTED_EXIT,
          "LUX-1006", source=PROGRESSIVE, requests={MOVIE: 1}),
    fails("progressive-410", write_progressive,
          {MOVIE: [status(410)] * PERMANENT}, SOURCE_NOT_SUPPORTED_EXIT,
          "LUX-1006", source=PROGRESSIVE, requests={MOVIE: 1}),
    recovers("progressive-503", write_progressive, {MOVIE: [status(503)]},
             {MOVIE: 2}, source=PROGRESSIVE),
    settles("progressive-permanent-503", write_progressive,
            {MOVIE: [status(503)] * PERMANENT}, source=PROGRESSIVE),
    recovers("progressive-reset-peer", write_progressive, {MOVIE: [reset()]},
             {MOVIE: 2}, source=PROGRESSIVE),
    recovers("progressive-truncated-body", write_progressive,
             {MOVIE: [truncate()]}, {MOVIE: 2}, source=PROGRESSIVE),
    recovers("progressive-short-content-length", write_progressive,
             {MOVIE: [short_length()]}, {MOVIE: 2}, source=PROGRESSIVE),
    recovers("progressive-permanent-short-content-length", write_progressive,
             {MOVIE: [short_length()] * PERMANENT}, {MOVIE: 2},
             source=PROGRESSIVE),
    Scenario("hls-segment-stalled", write_hls, {SEGMENT_ONE: [stall()]},
             SHORT_TIMEOUTS, least={SEGMENT_ONE: 2}),
    Scenario("hls-segment-stalled-midway", write_hls,
             {SEGMENT_THREE: [stall_midway()]}, SHORT_TIMEOUTS,
             least={SEGMENT_THREE: 2}),
    Scenario("hls-playlist-stalled", write_hls, {PLAYLIST: [stall()]},
             SHORT_TIMEOUTS, least={PLAYLIST: 2}),
    Scenario("progressive-stalled", write_progressive, {MOVIE: [stall()]},
             SHORT_TIMEOUTS, source=PROGRESSIVE, least={MOVIE: 2}),
    Scenario("progressive-stalled-midway", write_progressive,
             {MOVIE: [stall_midway()]}, SHORT_TIMEOUTS, outcome="settles",
             source=PROGRESSIVE),
    Scenario("unresolvable-host", None, {}, FAST_RETRY, outcome="settles",
             url="http://lux-fault-test.invalid/index.m3u8"),
    Scenario("refused-connection", None, {}, FAST_RETRY, outcome="settles",
             url="refused"),
)}


def refused_url():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    return f"http://127.0.0.1:{port}/index.m3u8"


def check_outcome(scenario, returncode, stderr, requests):
    problems = []
    typed = 11 <= returncode <= 14 and "LUX-" in stderr
    if scenario.outcome == "recovers":
        if returncode != 0:
            problems.append(f"expected recovered playback, got exit {returncode}")
    elif scenario.outcome == "fails":
        if returncode != scenario.exit_code or scenario.lux_code not in stderr:
            problems.append(
                f"expected exit {scenario.exit_code} with {scenario.lux_code}, "
                f"got exit {returncode}")
    elif returncode != 0 and not typed:
        problems.append(f"expected recovery or a typed error, got exit {returncode}")
    for path, count in scenario.requests.items():
        if requests.get(path, 0) != count:
            problems.append(f"expected {count} request(s) for {path}, saw "
                            f"{requests.get(path, 0)}")
    for path, count in scenario.least.items():
        if requests.get(path, 0) < count:
            problems.append(f"expected at least {count} requests for {path}, saw "
                            f"{requests.get(path, 0)}")
    return problems


def run_player(executable, scenario, url):
    try:
        result = subprocess.run(
            [executable, "--headless", *scenario.options, url],
            capture_output=True, check=False, timeout=RUN_TIMEOUT_SECONDS)
    except subprocess.TimeoutExpired:
        return None
    return result.returncode, result.stderr.decode(errors="replace")


def run_scenario(executable, fixtures, scenario):
    if scenario.build is None:
        url = refused_url() if scenario.url == "refused" else scenario.url
        outcome = run_player(executable, scenario, url)
        requests = {}
    else:
        with tempfile.TemporaryDirectory(prefix="cli-http-fault-", dir=".") as directory:
            root = pathlib.Path(directory).resolve()
            scenario.build(root, fixtures)
            with FaultServer(root, scenario.faults) as server:
                outcome = run_player(executable, scenario, server.url(scenario.source))
                requests = server.request_counts()
    if outcome is None:
        return [f"{scenario.name}: lux-cli did not finish within "
                f"{RUN_TIMEOUT_SECONDS} s"]
    returncode, stderr = outcome
    problems = check_outcome(scenario, returncode, stderr, requests)
    return [f"{scenario.name}: {problem}\n{stderr}" for problem in problems]


def main(arguments=None):
    arguments = sys.argv[1:] if arguments is None else arguments
    executable, fixtures, names = arguments[0], pathlib.Path(arguments[1]), arguments[2:]
    unknown = [name for name in names if name not in SCENARIOS]
    if unknown:
        sys.stderr.write(f"Unknown scenarios: {', '.join(unknown)}\n")
        return 2
    problems = []
    for name in names or SCENARIOS:
        problems += run_scenario(executable, fixtures, SCENARIOS[name])
    for problem in problems:
        sys.stderr.write(problem + "\n")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
