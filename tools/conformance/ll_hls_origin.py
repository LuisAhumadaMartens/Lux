import http.server
import socketserver
import sys
import threading
import time
import urllib.parse

PACKET_BYTES = 188
NULL_PACKET = b"\x47\x1f\xff\x10" + b"\xff" * (PACKET_BYTES - 4)
SEGMENT_SECONDS = 2
HISTORY_URI = "history.ts"
PLAYLIST_PATH = "/index.m3u8"
MULTIVARIANT_PATH = "/master.m3u8"
RENDITION_PLAYLIST = "index.m3u8"
RENDITION_BANDWIDTHS = (800000, 1600000, 3200000, 6400000)
LINK_CHUNK_BYTES = 4096


def evidence_time_ns():
    if sys.platform == "darwin":
        return time.clock_gettime_ns(time.CLOCK_MONOTONIC_RAW)
    return time.monotonic_ns()


def split_rendition(path):
    pieces = path.lstrip("/").split("/", 1)
    if (len(pieces) == 2 and pieces[0].startswith("r")
            and pieces[0][1:].isdigit()):
        return int(pieces[0][1:]), "/" + pieces[1]
    return 0, path


def pad_transport_stream(content, size):
    packets = [content[offset:offset + PACKET_BYTES]
               for offset in range(0, len(content), PACKET_BYTES)]
    extra = max(0, size // PACKET_BYTES - len(packets))
    padded = []
    added = 0
    for index, packet in enumerate(packets):
        padded.append(packet)
        due = extra * (index + 1) // len(packets)
        padded.extend([NULL_PACKET] * (due - added))
        added = due
    return b"".join(padded)


class Link:
    def __init__(self, schedule, clock=time.monotonic, sleep=time.sleep):
        self.schedule = tuple(sorted(schedule))
        self._clock = clock
        self._sleep = sleep
        self._lock = threading.Lock()
        self._free_at = 0.0
        self.started_at = None

    def start(self):
        self.started_at = self._clock()

    def elapsed(self):
        return 0.0 if self.started_at is None else self._clock() - self.started_at

    def bits_per_second(self, elapsed):
        rate = self.schedule[0][1]
        for at, value in self.schedule:
            if elapsed >= at:
                rate = value
        return rate

    def carry(self, size, ready_at=None):
        with self._lock:
            start = max(self._clock() if ready_at is None else ready_at,
                        self._free_at)
            self._free_at = start + size * 8 / self.bits_per_second(self.elapsed())
            until = self._free_at
        delay = until - self._clock()
        if delay > 0:
            self._sleep(delay)
        return until


class Fault:
    def __init__(self, when, nth, status=None, extra_skipped=0, hold_parts=0):
        self.when = when
        self.nth = nth
        self.status = status
        self.extra_skipped = extra_skipped
        self.hold_parts = hold_parts


class Request:
    def __init__(self, path, query):
        self.path = path
        self.query = query
        self.status = None
        self.early = False
        self.parts_published_during_fault = 0
        self.received_at_ns = evidence_time_ns()
        self.replied_at_ns = None
        self.sent_at_ns = None
        self.rendition, self.local = split_rendition(path)

    def directives(self):
        return {name: value for name, value in self.query.items()
                if name.startswith("_HLS_")}

    def is_playlist(self):
        return self.local in (PLAYLIST_PATH, MULTIVARIANT_PATH)

    def is_multivariant(self):
        return self.path == MULTIVARIANT_PATH


class LowLatencyOrigin(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def server_bind(self):
        socketserver.TCPServer.server_bind(self)
        self.server_name, self.server_port = self.server_address[:2]

    def __init__(self, segments, history_segments=6, parts_per_segment=4,
                 part_seconds=0.5, skip_boundary_seconds=12.0,
                 can_block_reload=True, can_skip=True, faults=(),
                 block_timeout_seconds=6.0, part_hold_back_seconds=None,
                 hold_hinted_parts=False, renditions=None,
                 rendition_reports=True, discontinuity_every=None,
                 link=None):
        super().__init__(("127.0.0.1", 0), _Handler)
        self.renditions = [
            [bytes(segment) for segment in rendition]
            for rendition in (renditions if renditions is not None
                              else [segments])]
        self.multivariant = renditions is not None
        self.rendition_reports = rendition_reports
        self.discontinuity_every = discontinuity_every
        self.link = link
        self.segments = self.renditions[0]
        self.history_segments = history_segments
        self.parts_per_segment = parts_per_segment
        self.part_seconds = part_seconds
        self.skip_boundary_seconds = skip_boundary_seconds
        self.can_block_reload = can_block_reload
        self.can_skip = can_skip
        self.block_timeout_seconds = block_timeout_seconds
        self.part_hold_back_seconds = (
            3 * part_seconds if part_hold_back_seconds is None
            else part_hold_back_seconds)
        self.hold_hinted_parts = hold_hinted_parts
        self.faults = list(faults)
        self.published = 0
        self.waiting = 0
        self.requests = []
        self.condition = threading.Condition()
        self.closing = threading.Event()
        self._counts = {"blocking": 0, "delta": 0}
        self._thread = threading.Thread(
            target=self.serve_forever, kwargs={"poll_interval": 0.01})
        self._pacer = None

    def __enter__(self):
        self._thread.start()
        return self

    def __exit__(self, *exception):
        self.closing.set()
        with self.condition:
            self.condition.notify_all()
        if self._pacer is not None:
            self._pacer.join()
        self.shutdown()
        self.server_close()
        self._thread.join()

    def url(self, path=PLAYLIST_PATH):
        return f"http://127.0.0.1:{self.server_port}{path}"

    def total_parts(self):
        return len(self.segments) * self.parts_per_segment

    def publish(self, count=1):
        with self.condition:
            self.published = min(self.total_parts(), self.published + count)
            self.condition.notify_all()

    def starts_discontinuity(self, index):
        if self.discontinuity_every is None:
            return index == 0
        return index % self.discontinuity_every == 0

    def start_pacing(self, interval_seconds):
        self._pacer = threading.Thread(
            target=self._pace, args=(interval_seconds,))
        self._pacer.start()

    def _pace(self, interval_seconds, clock=time.monotonic):
        due = clock() + interval_seconds
        while not self.closing.wait(max(0.0, due - clock())):
            with self.condition:
                if self.published >= self.total_parts():
                    return
                self.published += 1
                self.condition.notify_all()
            due += interval_seconds

    def ended(self):
        return self.published >= self.total_parts()

    def complete_segments(self):
        return self.published // self.parts_per_segment

    def playlist_requests(self):
        with self.condition:
            return [request for request in self.requests if request.is_playlist()]

    def media_requests(self):
        with self.condition:
            return [request.path for request in self.requests
                    if not request.is_playlist()]

    def part_uri(self, msn, part):
        return f"part.{msn}.{part}.ts"

    def segment_uri(self, msn):
        return f"seg.{msn}.ts"

    def skippable_segments(self):
        window = int(self.skip_boundary_seconds // SEGMENT_SECONDS)
        return max(0, self.history_segments + self.complete_segments() - window)

    def render_multivariant(self):
        lines = ["#EXTM3U", "#EXT-X-VERSION:9"]
        for index in range(len(self.renditions)):
            bandwidth = RENDITION_BANDWIDTHS[index % len(RENDITION_BANDWIDTHS)]
            lines.append(f"#EXT-X-STREAM-INF:BANDWIDTH={bandwidth},"
                         f"RESOLUTION={160 * (index + 1)}x{90 * (index + 1)}")
            lines.append(f"r{index}/{RENDITION_PLAYLIST}")
        return "\n".join(lines) + "\n"

    def render_playlist(self, skip=False, extra_skipped=0, rendition=0):
        segments = self.renditions[rendition]
        complete = self.complete_segments()
        skipped = self.skippable_segments() if skip else 0
        lines = ["#EXTM3U", "#EXT-X-VERSION:9",
                 f"#EXT-X-TARGETDURATION:{SEGMENT_SECONDS}"]
        control = []
        if self.can_block_reload:
            control.append("CAN-BLOCK-RELOAD=YES")
        if self.can_skip:
            control.append(f"CAN-SKIP-UNTIL={self.skip_boundary_seconds:.1f}")
        control.append(f"PART-HOLD-BACK={self.part_hold_back_seconds:.1f}")
        lines.append("#EXT-X-SERVER-CONTROL:" + ",".join(control))
        lines.append(f"#EXT-X-PART-INF:PART-TARGET={self.part_seconds:.1f}")
        lines.append("#EXT-X-MEDIA-SEQUENCE:0")
        if skipped > 0:
            lines.append(f"#EXT-X-SKIP:SKIPPED-SEGMENTS={skipped + extra_skipped}")
        for msn in range(skipped, self.history_segments):
            lines.append(f"#EXTINF:{SEGMENT_SECONDS:.1f},")
            lines.append(HISTORY_URI)
        for index in range(len(segments)):
            msn = self.history_segments + index
            first = index * self.parts_per_segment
            if msn < skipped:
                continue
            if self.starts_discontinuity(index) and self.published >= first:
                lines.append("#EXT-X-DISCONTINUITY")
            for part in range(self.parts_per_segment):
                if first + part >= self.published:
                    break
                flags = ",INDEPENDENT=YES" if part == 0 else ""
                lines.append(
                    f"#EXT-X-PART:DURATION={self.part_seconds:.1f},"
                    f"URI=\"{self.part_uri(msn, part)}\"{flags}")
            if index < complete:
                lines.append(f"#EXTINF:{SEGMENT_SECONDS:.1f},")
                lines.append(self.segment_uri(msn))
        if self.ended():
            lines.append("#EXT-X-ENDLIST")
        else:
            msn = self.history_segments + self.published // self.parts_per_segment
            part = self.published % self.parts_per_segment
            lines.append(
                "#EXT-X-PRELOAD-HINT:TYPE=PART,"
                f"URI=\"{self.part_uri(msn, part)}\"")
        if self.multivariant and self.rendition_reports and self.published > 0:
            last = self.published - 1
            for other in range(len(self.renditions)):
                if other != rendition:
                    lines.append(
                        "#EXT-X-RENDITION-REPORT:"
                        f"URI=\"../r{other}/{RENDITION_PLAYLIST}\","
                        f"LAST-MSN={self.history_segments + last // self.parts_per_segment},"
                        f"LAST-PART={last % self.parts_per_segment}")
        return "\n".join(lines) + "\n"

    def part_reached(self, msn, part):
        index = msn - self.history_segments
        if index < 0:
            return True
        if part is None:
            return self.published >= (index + 1) * self.parts_per_segment
        return self.published > index * self.parts_per_segment + part

    def hinted_part(self):
        if self.ended():
            return None
        return (self.history_segments + self.published // self.parts_per_segment,
                self.published % self.parts_per_segment)

    def part_of(self, path):
        pieces = split_rendition(path)[1].lstrip("/").split(".")
        if (len(pieces) != 4 or pieces[0] != "part" or pieces[3] != "ts"
                or not pieces[1].isdigit() or not pieces[2].isdigit()):
            return None
        return int(pieces[1]), int(pieces[2])

    def over_advanced(self, msn):
        index = msn - self.history_segments
        return index > self.published // self.parts_per_segment + 2

    def take_fault(self, when):
        self._counts[when] += 1
        for fault in self.faults:
            if fault.when == when and fault.nth == self._counts[when]:
                return fault
        return None

    def media_body(self, path):
        rendition, local = split_rendition(path)
        if rendition >= len(self.renditions):
            return None
        name = local.lstrip("/")
        if name == HISTORY_URI:
            return self.renditions[rendition][0]
        pieces = name.split(".")
        if len(pieces) == 3 and pieces[0] == "seg" and pieces[2] == "ts":
            return self._segment_body(rendition, int(pieces[1]), None)
        if len(pieces) == 4 and pieces[0] == "part" and pieces[3] == "ts":
            return self._segment_body(rendition, int(pieces[1]), int(pieces[2]))
        return None

    def _segment_body(self, rendition, msn, part):
        index = msn - self.history_segments
        segments = self.renditions[rendition]
        if not 0 <= index < len(segments) or not self.part_reached(msn, part):
            return None
        content = segments[index]
        if part is None:
            return content
        packets = len(content) // PACKET_BYTES
        first = packets * part // self.parts_per_segment * PACKET_BYTES
        last = packets * (part + 1) // self.parts_per_segment * PACKET_BYTES
        if part + 1 == self.parts_per_segment:
            last = len(content)
        return content[first:last]


class _Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        return

    def handle(self):
        try:
            super().handle()
        except (ConnectionError, TimeoutError):
            pass

    def do_GET(self):
        parsed = urllib.parse.urlsplit(self.path)
        query = dict(urllib.parse.parse_qsl(parsed.query, keep_blank_values=True))
        request = Request(parsed.path, query)
        server = self.server
        with server.condition:
            server.requests.append(request)
        self.record = request
        if request.is_multivariant():
            self._reply(200, server.render_multivariant().encode(),
                        "application/vnd.apple.mpegurl")
        elif request.is_playlist():
            self._playlist(request)
        else:
            self._media(request)

    def _playlist(self, request):
        server = self.server
        query = request.query
        blocking = "_HLS_msn" in query and server.can_block_reload
        delta = query.get("_HLS_skip") in ("YES", "v2") and server.can_skip
        with server.condition:
            fault = server.take_fault("blocking") if blocking else None
            if fault is not None and fault.hold_parts:
                published = server.published
                self._wait_until(lambda: server.published >= published + fault.hold_parts)
                request.parts_published_during_fault = server.published - published
        if fault is not None and fault.status is not None:
            self._status(fault.status)
            return
        if blocking and not self._wait_for(query):
            self._status(503)
            return
        if blocking and server.over_advanced(int(query["_HLS_msn"])):
            self._status(400)
            return
        with server.condition:
            delta_fault = None
            if delta and server.skippable_segments() > 0:
                delta_fault = server.take_fault("delta")
            extra = delta_fault.extra_skipped if delta_fault is not None else 0
            body = server.render_playlist(
                skip=delta, extra_skipped=extra, rendition=request.rendition)
        self._reply(200, body.encode(), "application/vnd.apple.mpegurl")

    def _wait_for(self, query):
        server = self.server
        msn = int(query["_HLS_msn"])
        part = int(query["_HLS_part"]) if "_HLS_part" in query else None
        with server.condition:
            if server.over_advanced(msn):
                return True
            return self._wait_until(lambda: server.part_reached(msn, part))

    def _wait_until(self, ready):
        server = self.server
        server.waiting += 1
        server.condition.notify_all()
        try:
            return server.condition.wait_for(
                lambda: server.closing.is_set() or server.ended() or ready(),
                server.block_timeout_seconds)
        finally:
            server.waiting -= 1

    def _media(self, request):
        server = self.server
        part = server.part_of(request.path)
        with server.condition:
            request.early = part is not None and part == server.hinted_part()
            if request.early and server.hold_hinted_parts:
                self._hold_until(part)
            body = server.media_body(request.path)
        if body is None:
            self._status(404)
            return
        start, end, code = 0, len(body) - 1, 200
        requested = self.headers.get("Range")
        if requested is not None:
            unit, _, value = requested.partition("=")
            first, _, last = value.partition("-")
            if unit != "bytes" or not first.isdigit():
                self._status(416)
                return
            start = int(first)
            end = min(int(last), end) if last.isdigit() else end
            if start > end:
                self._status(416)
                return
            code = 206
        self._reply(code, body[start:end + 1], "video/mp2t",
                    content_range=(start, end, len(body)) if code == 206 else None)

    def _hold_until(self, part):
        server = self.server
        server.waiting += 1
        server.condition.notify_all()
        try:
            server.condition.wait_for(
                lambda: server.closing.is_set() or server.part_reached(*part),
                server.block_timeout_seconds)
        finally:
            server.waiting -= 1

    def _status(self, code):
        self._reply(code, b"scripted", "text/plain")

    def _reply(self, code, body, content_type, content_range=None):
        self.record.replied_at_ns = evidence_time_ns()
        self.record.status = code
        self.send_response(code)
        if content_range is not None:
            self.send_header("Content-Range", "bytes %d-%d/%d" % content_range)
        self.send_header("Content-Type", content_type)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        link = self.server.link
        if link is None:
            self.wfile.write(body)
        else:
            ready_at = None
            for offset in range(0, len(body), LINK_CHUNK_BYTES):
                chunk = body[offset:offset + LINK_CHUNK_BYTES]
                ready_at = link.carry(len(chunk), ready_at)
                self.wfile.write(chunk)
        self.record.sent_at_ns = evidence_time_ns()
