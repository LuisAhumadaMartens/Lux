import http.server
import re
import threading
import time
from pathlib import Path

CHUNK_BYTES = 16384
POLL_INTERVAL_S = 0.02
RANGE = re.compile(r"bytes=(?P<first>\d*)-(?P<last>\d*)$")


class LinkPacer:
    def __init__(self, bytes_per_second, clock=time.monotonic):
        if bytes_per_second <= 0:
            raise ValueError("the link rate must be positive")
        self.rate = bytes_per_second
        self.clock = clock
        self.lock = threading.Lock()
        self.free_at = clock()

    def delay(self, size):
        with self.lock:
            now = self.clock()
            start = max(now, self.free_at)
            self.free_at = start + size / self.rate
            return self.free_at - now


def parse_range(header, size):
    match = RANGE.match(header)
    if not match or (not match["first"] and not match["last"]):
        return None
    if not match["first"]:
        length = int(match["last"])
        if length == 0:
            return None
        return max(0, size - length), size - 1
    first = int(match["first"])
    last = min(int(match["last"]) if match["last"] else size - 1, size - 1)
    if first >= size or last < first:
        return None
    return first, last


def make_handler(directory, pacer, pause):
    root = Path(directory).resolve()

    class Handler(http.server.BaseHTTPRequestHandler):
        def target(self):
            name = self.path.split("?", 1)[0].lstrip("/")
            served = {
                entry.name: entry for entry in root.iterdir() if entry.is_file()
            }
            return served.get(name)

        def reply(self, code, headers, body=b""):
            self.send_response(code)
            for name, value in headers.items():
                self.send_header(name, value)
            if "Content-Length" not in headers:
                self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            if body:
                self.wfile.write(body)

        def do_GET(self):
            path = self.target()
            if path is None:
                self.reply(404, {})
                return
            size = path.stat().st_size
            header = self.headers.get("Range")
            span = (0, size - 1) if header is None else parse_range(header, size)
            if span is None:
                self.reply(416, {"Content-Range": f"bytes */{size}"})
                return
            first, last = span
            headers = {"Content-Type": "application/octet-stream", "Accept-Ranges": "bytes",
                       "Content-Length": str(last - first + 1)}
            if header is not None:
                headers["Content-Range"] = f"bytes {first}-{last}/{size}"
            self.reply(200 if header is None else 206, headers)
            try:
                self.stream(path, first, last)
            except (BrokenPipeError, ConnectionResetError):
                self.close_connection = True

        def stream(self, path, first, last):
            with path.open("rb") as source:
                source.seek(first)
                remaining = last - first + 1
                while remaining > 0:
                    chunk = source.read(min(CHUNK_BYTES, remaining))
                    if not chunk:
                        return
                    pause(pacer.delay(len(chunk)))
                    self.wfile.write(chunk)
                    remaining -= len(chunk)

        def log_message(self, format, *arguments):
            return

    return Handler


class ShapedServer:
    def __init__(self, directory, bytes_per_second, clock=time.monotonic, pause=time.sleep):
        self.pacer = LinkPacer(bytes_per_second, clock)
        self.server = http.server.ThreadingHTTPServer(
            ("127.0.0.1", 0), make_handler(directory, self.pacer, lambda seconds: pause(max(0.0, seconds))))
        self.server.daemon_threads = True
        self.thread = threading.Thread(
            target=self.server.serve_forever, kwargs={"poll_interval": POLL_INTERVAL_S}, daemon=True)

    def url(self, name):
        return f"http://127.0.0.1:{self.server.server_address[1]}/{name}"

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *exception):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()
