import http.server
import pathlib
import subprocess
import sys
import threading
import time


SEGMENT_SECONDS = 2
STREAM_AGE_SECONDS = 600
OFFSET_SECONDS = 30
TOLERANCE_SEGMENTS = 4
REQUEST_TIMEOUT_SECONDS = 30


class LiveOrigin:
    def __init__(self, init_segment):
        self.init_segment = init_segment
        self.available_from = int(time.time()) - STREAM_AGE_SECONDS
        self.first_segment = None
        self.asked = threading.Event()
        self._lock = threading.Lock()
        origin = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                origin.answer(self)

            def log_message(self, *arguments):
                pass

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.server.daemon_threads = True
        self.thread = threading.Thread(target=self.server.serve_forever)

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *exception):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()

    def url(self):
        host, port = self.server.server_address
        return f"http://{host}:{port}/live.mpd"

    def manifest(self):
        started = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(self.available_from))
        return (
            '<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="dynamic" '
            f'availabilityStartTime="{started}" minimumUpdatePeriod="PT30S" '
            'timeShiftBufferDepth="PT2M" suggestedPresentationDelay="PT6S" minBufferTime="PT2S">'
            '<Period id="p" start="PT0S">'
            '<AdaptationSet contentType="video" mimeType="video/mp4">'
            '<Representation id="v" bandwidth="300000" codecs="avc1.64001e" width="640" height="360">'
            f'<SegmentTemplate duration="{SEGMENT_SECONDS}" startNumber="0" '
            'initialization="init.mp4" media="$Number$.m4s"/>'
            "</Representation></AdaptationSet></Period></MPD>"
        ).encode("ascii")

    def answer(self, handler):
        name = handler.path.rpartition("/")[2]
        files = {"live.mpd": ("application/dash+xml", self.manifest()),
                 "init.mp4": ("video/mp4", self.init_segment)}
        if name in files:
            content_type, body = files[name]
            handler.send_response(200)
            handler.send_header("Content-Type", content_type)
            handler.send_header("Content-Length", str(len(body)))
            handler.end_headers()
            handler.wfile.write(body)
            return
        stem = name.removesuffix(".m4s")
        if stem != name and stem.isdigit():
            edge = int((time.time() - self.available_from) // SEGMENT_SECONDS)
            with self._lock:
                if self.first_segment is None:
                    self.first_segment = int(stem) - edge
                    self.asked.set()
        handler.send_error(404)


def first_segment_from_edge(player, init_segment, offset_seconds):
    with LiveOrigin(init_segment) as origin:
        command = [player, "--headless"]
        if offset_seconds:
            command += ["--wall-clock-offset-ms", str(offset_seconds * 1000)]
        process = subprocess.Popen([*command, origin.url()], stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        try:
            if not origin.asked.wait(REQUEST_TIMEOUT_SECONDS):
                raise AssertionError(f"no media segment was requested with offset {offset_seconds} s")
        finally:
            process.kill()
            process.wait()
        return origin.first_segment


def main():
    capture_player, plain_player = sys.argv[1], sys.argv[2]
    init_segment = pathlib.Path(sys.argv[3]).read_bytes()
    refused = subprocess.run(
        [plain_player, "--headless", "--wall-clock-offset-ms", "30000", "unused.mpd"],
        capture_output=True, text=True, timeout=REQUEST_TIMEOUT_SECONDS, check=False)
    assert refused.returncode == 2, refused.returncode
    assert "cannot offset its clock" in refused.stderr, refused.stderr
    on_time = first_segment_from_edge(capture_player, init_segment, 0)
    for offset_seconds in (OFFSET_SECONDS, -OFFSET_SECONDS):
        moved = first_segment_from_edge(capture_player, init_segment, offset_seconds) - on_time
        expected = offset_seconds // SEGMENT_SECONDS
        assert abs(moved - expected) <= TOLERANCE_SEGMENTS, (
            f"a clock {offset_seconds} s off moved the first segment by {moved}; "
            f"expected {expected}")
        print(f"a clock {offset_seconds} s off moved the first segment by {moved}")


if __name__ == "__main__":
    main()
