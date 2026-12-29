import http.client
import http.server
import json
import threading
import time
import urllib.parse


REPRESENTATIONS = ("A48", "V300")
MANIFEST_NAME = "Manifest.mpd"
UPSTREAM_TIMEOUT_SECONDS = 10
UNREACHABLE_STATUS = 502


def relayed_name(path):
    if path == f"/{MANIFEST_NAME}":
        return MANIFEST_NAME
    for representation in REPRESENTATIONS:
        prefix = f"/{representation}/"
        if not path.startswith(prefix):
            continue
        name = path[len(prefix):]
        if name == "init.mp4":
            return f"{representation}/init.mp4"
        stem = name.removesuffix(".m4s")
        if stem != name and stem.isascii() and stem.isdigit():
            return f"{representation}/{int(stem)}.m4s"
    return None


class RelayHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def __init__(self, *args, relay, **kwargs):
        self.relay = relay
        self.upstream = None
        super().__init__(*args, **kwargs)

    def do_GET(self):
        name = relayed_name(self.path)
        if name is None:
            status, body = 404, b""
        else:
            status, body = self.fetch(name)
        self.relay.record(self.path, status)
        content_type = "application/dash+xml" if name == MANIFEST_NAME else "video/mp4"
        try:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            self.close_connection = True

    def fetch(self, name):
        for attempt in (1, 2):
            if self.upstream is None:
                self.upstream = self.relay.connect()
            try:
                self.upstream.request("GET", self.relay.base_path + name)
                response = self.upstream.getresponse()
                return response.status, response.read()
            except (http.client.HTTPException, OSError):
                self.upstream.close()
                self.upstream = None
                if attempt == 2:
                    break
        return UNREACHABLE_STATUS, b""

    def finish(self):
        if self.upstream is not None:
            self.upstream.close()
        super().finish()

    def log_message(self, *arguments):
        pass


class Relay:
    def __init__(self, manifest_url):
        upstream = urllib.parse.urlsplit(manifest_url)
        directory, _, name = upstream.path.rpartition("/")
        if upstream.scheme not in ("http", "https") or name != MANIFEST_NAME:
            raise ValueError(f"cannot relay {manifest_url}")
        self.base_path = f"{directory}/"
        self._secure = upstream.scheme == "https"
        self._netloc = upstream.netloc
        self._requests = []
        self._lock = threading.Lock()
        self._started = time.monotonic()
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), self._handler)
        self.server.daemon_threads = True
        self.thread = threading.Thread(target=self.server.serve_forever)

    def _handler(self, *args):
        return RelayHandler(*args, relay=self)

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *exception):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()

    def connect(self):
        connection = (http.client.HTTPSConnection if self._secure
                      else http.client.HTTPConnection)
        return connection(self._netloc, timeout=UPSTREAM_TIMEOUT_SECONDS)

    def url(self):
        host, port = self.server.server_address
        return f"http://{host}:{port}/{MANIFEST_NAME}"

    def record(self, path, status):
        with self._lock:
            self._requests.append(
                {"ms": round((time.monotonic() - self._started) * 1000),
                 "path": path, "status": status})

    def requests(self):
        with self._lock:
            return list(self._requests)

    def write(self, destination):
        with destination.open("w", encoding="utf-8") as record:
            for request in self.requests():
                record.write(json.dumps(request) + "\n")
