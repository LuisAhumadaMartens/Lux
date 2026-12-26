import http.client
import http.server
import json
import pathlib
import tempfile
import threading
import unittest
import urllib.request
from unittest.mock import patch

from live_acceptance import CheckFailed
from live_chunked_dash import (CLOCK_PATH, FIXTURE_PATH, MANIFEST_PATH, SEGMENT_US,
                               check_early_presentation, first_presented, fixture_resource,
                               main, origin_date, recording_origin, segment_number, segment_windows)
from live_frame_latency import clock_ns

VIDEO = FIXTURE_PATH + "V300/"


def delivery(path, last_piece_ns, status=200, method="GET"):
    return {"path": path, "method": method, "status": status, "start_ns": 0,
            "first_byte_ns": last_piece_ns // 2, "last_piece_ns": last_piece_ns,
            "end_ns": last_piece_ns + 10, "bytes": 100}


def presented(pts_us, time_ns):
    return {"kind": "video_presented", "pts_us": pts_us, "t": time_ns}


def segment(number, end_ns):
    return delivery(f"{VIDEO}{number}.m4s", end_ns)


class SegmentNumberTest(unittest.TestCase):
    def test_reads_the_number_of_a_video_segment(self):
        self.assertEqual(segment_number(f"{VIDEO}899159541.m4s"), 899159541)

    def test_ignores_audio_init_and_manifest_paths(self):
        for path in ("/livesim2/testpic_2s/A48/5.m4s", f"{VIDEO}init.mp4",
                     "/livesim2/testpic_2s/Manifest.mpd", f"{VIDEO}x.m4s"):
            self.assertIsNone(segment_number(path), path)

    def test_keeps_the_first_successful_get_of_each_segment(self):
        windows = segment_windows([delivery(f"{VIDEO}3.m4s", 5, status=425), segment(3, 20),
                                   segment(3, 40), delivery(f"{VIDEO}4.m4s", 60, method="HEAD")])
        self.assertEqual(windows, {3: (10, 20)})


class FirstPresentedTest(unittest.TestCase):
    def test_takes_the_earliest_frame_of_each_segment(self):
        records = [presented(2 * SEGMENT_US, 100), presented(2 * SEGMENT_US + 33_000, 133),
                   {"kind": "live", "pts_us": 3 * SEGMENT_US, "t": 50},
                   presented(3 * SEGMENT_US, 200)]
        self.assertEqual(first_presented(records), {2: 100, 3: 200})


class EarlyPresentationTest(unittest.TestCase):
    def test_frames_shown_before_their_requests_end_pass(self):
        deliveries = [segment(number, 1_000 + number) for number in range(10, 14)]
        records = [presented(number * SEGMENT_US, 500 + number) for number in range(10, 14)]
        self.assertEqual(check_early_presentation(deliveries, records), [10, 11, 12, 13])

    def test_too_few_early_segments_fail_with_the_margins(self):
        deliveries = [segment(number, 1_000_000_000) for number in range(10, 14)]
        records = [presented(10 * SEGMENT_US, 900_000_000), presented(11 * SEGMENT_US, 800_000_000)]
        records += [presented(number * SEGMENT_US, 3_000_000_000) for number in (12, 13)]
        with self.assertRaisesRegex(CheckFailed, r"only 2 of 4 segments.*12: -2000 ms"):
            check_early_presentation(deliveries, records)

    def test_frames_from_segments_that_were_never_requested_fail(self):
        with self.assertRaisesRegex(CheckFailed, "fall in segments 50 to 50"):
            check_early_presentation([segment(10, 1)], [presented(50 * SEGMENT_US, 0)])

    def test_frames_outside_payload_delivery_do_not_count(self):
        for when in (49, 100, 105):
            with self.subTest(when=when), self.assertRaisesRegex(CheckFailed, "only 0 of 1"):
                check_early_presentation([segment(10, 100)], [presented(10 * SEGMENT_US, when)],
                                         minimum=1)

    def test_no_segment_or_no_frame_fails(self):
        with self.assertRaisesRegex(CheckFailed, "no video segment"):
            check_early_presentation([], [presented(0, 0)])
        with self.assertRaisesRegex(CheckFailed, "no video frame"):
            check_early_presentation([segment(0, 1)], [])


class SlowSegments(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        pass

    def do_HEAD(self):
        self.send_response_only(200)
        self.send_header("Date", "Sat, 26 Dec 2026 21:00:00 GMT")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_GET(self):
        self.server.requests.append((self.path, self.headers))
        if self.path.endswith(("/8.m4s", "/9.m4s")):
            self.send_response(200)
            if self.path.endswith("/8.m4s"):
                self.send_header("Content-Length", "8")
                body = b"moof"
            else:
                self.send_header("Transfer-Encoding", "chunked")
                body = b"4\r\nmoof\r\n"
            self.end_headers()
            self.wfile.write(body)
            self.close_connection = True
            return
        if self.path.endswith("425.m4s"):
            self.send_response(425)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response_only(200, "Fixture response")
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("X-Fixture", "upstream only")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        self.wfile.write(b"4\r\nmoof\r\n")
        self.wfile.flush()
        if self.server.release_tail.wait(timeout=5):
            self.wfile.write(b"4\r\nmdat\r\n0\r\n\r\n")


class FixtureResourceTest(unittest.TestCase):
    def test_paths_from_the_pinned_manifest(self):
        self.assertEqual(fixture_resource(MANIFEST_PATH), (MANIFEST_PATH, "application/dash+xml"))
        self.assertEqual(fixture_resource(CLOCK_PATH), (CLOCK_PATH, "text/plain"))
        for track, media_type in (("A48", "audio/mp4"), ("V300", "video/mp4")):
            for resource in ("init.mp4", "0.m4s", "899159541.m4s"):
                path = f"{FIXTURE_PATH}{track}/{resource}"
                self.assertEqual(fixture_resource(path), (path, media_type))

    def test_unrecognised_targets_are_outside_the_fixture(self):
        for path in ("/", MANIFEST_PATH + "?other", VIDEO + "07.m4s", VIDEO + "extra/7.m4s",
                     FIXTURE_PATH + "other/init.mp4", VIDEO + "9" * 20 + ".m4s"):
            self.assertIsNone(fixture_resource(path), path)

    def test_date_requires_a_single_canonical_http_date(self):
        date = "Sat, 26 Dec 2026 21:00:00 GMT"
        self.assertEqual(origin_date(date), date)
        for value in (None, "unknown", date + ", " + date, date.replace("Dec", "XYZ"),
                      date.replace("GMT", "UTC")):
            self.assertIsNone(origin_date(value))


class RecordingOriginTest(unittest.TestCase):
    def setUp(self):
        self.upstream = http.server.ThreadingHTTPServer(("127.0.0.1", 0), SlowSegments)
        self.upstream.requests = []
        self.upstream.release_tail = threading.Event()
        self.thread = threading.Thread(target=self.upstream.serve_forever)
        self.thread.start()
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = pathlib.Path(directory.name)

    def tearDown(self):
        self.upstream.shutdown()
        self.thread.join()
        self.upstream.server_close()

    def test_forwards_each_piece_as_it_arrives_and_records_the_request(self):
        upstream = f"127.0.0.1:{self.upstream.server_port}"
        with recording_origin(self.directory, upstream) as (base, deliveries):
            request = urllib.request.Request(f"{base}{VIDEO}7.m4s", headers={"Range": "bytes=0-3"})
            with urllib.request.urlopen(request, timeout=4) as response:
                self.assertEqual(response.reason, "OK")
                self.assertEqual(response.headers["Content-Type"], "video/mp4")
                self.assertEqual(response.headers["Connection"], "close")
                self.assertIsNone(response.headers["X-Fixture"])
                first = response.read(4)
                received_ns = clock_ns()
                self.upstream.release_tail.set()
                rest = response.read()
            request = urllib.request.Request(f"{base}{CLOCK_PATH}", method="HEAD")
            with urllib.request.urlopen(request) as response:
                self.assertEqual(response.headers["Date"], "Sat, 26 Dec 2026 21:00:00 GMT")
        self.assertEqual(first + rest, b"moofmdat")
        [(path, headers)] = self.upstream.requests
        self.assertEqual(path, f"{VIDEO}7.m4s")
        self.assertIsNone(headers["Range"])
        by_method = {delivery["method"]: delivery for delivery in deliveries}
        get, head = by_method["GET"], by_method["HEAD"]
        self.assertEqual((get["path"], get["status"], get["bytes"]), (f"{VIDEO}7.m4s", 200, 8))
        self.assertLessEqual(get["first_byte_ns"], received_ns)
        self.assertLessEqual(received_ns, get["last_piece_ns"])
        self.assertLessEqual(get["last_piece_ns"], get["end_ns"])
        self.assertEqual((head["method"], head["bytes"]), ("HEAD", 0))
        trace = (self.directory / "origin.jsonl").read_text(encoding="utf-8")
        self.assertEqual([json.loads(line) for line in trace.splitlines()], deliveries)

    def test_unknown_resource_never_reaches_livesim2(self):
        upstream = f"127.0.0.1:{self.upstream.server_port}"
        with recording_origin(self.directory, upstream) as (base, deliveries):
            with self.assertRaises(urllib.error.HTTPError) as raised:
                urllib.request.urlopen(f"{base}/other.mpd")
        self.assertEqual(raised.exception.code, 404)
        raised.exception.close()
        self.assertEqual(self.upstream.requests, [])
        self.assertEqual(deliveries, [])

    def test_truncated_upstream_bodies_never_complete(self):
        upstream = f"127.0.0.1:{self.upstream.server_port}"
        with recording_origin(self.directory, upstream) as (base, deliveries):
            for number in (8, 9):
                with self.subTest(number=number):
                    with urllib.request.urlopen(f"{base}{VIDEO}{number}.m4s", timeout=4) as response:
                        with self.assertRaises(http.client.IncompleteRead) as raised:
                            response.read()
                        self.assertEqual(raised.exception.partial, b"moof")
        self.assertEqual(deliveries, [])

    def test_passes_an_early_request_status_through(self):
        upstream = f"127.0.0.1:{self.upstream.server_port}"
        with recording_origin(self.directory, upstream) as (base, deliveries):
            with self.assertRaises(urllib.error.HTTPError) as raised:
                urllib.request.urlopen(f"{base}{VIDEO}425.m4s")
        self.assertEqual(raised.exception.code, 425)
        raised.exception.close()
        self.assertEqual(deliveries[0]["status"], 425)


class MainTest(unittest.TestCase):
    def test_a_failure_is_an_annotation_on_actions(self):
        with patch("live_chunked_dash.run", side_effect=CheckFailed("no video frame")), \
                patch.dict("os.environ", {"GITHUB_ACTIONS": "true"}), \
                patch("sys.stderr") as stderr:
            self.assertEqual(main(["lux-cli", "/tmp/out"]), 1)
        stderr.write.assert_any_call("::error::Chunked LL-DASH: no video frame")


if __name__ == "__main__":
    unittest.main()
