import http.server
import pathlib
import tempfile
import threading
import time
import unittest
import urllib.request
from unittest.mock import patch

from live_acceptance import CheckFailed
from live_chunked_dash import (MANIFEST_PATH, SEGMENT_US, check_early_presentation,
                               first_presented, main, recording_origin, segment_ends,
                               segment_number)

VIDEO = "/livesim2/tsbd_30/testpic_2s/V300/"


def delivery(path, end_ns, status=200, method="GET"):
    return {"path": path, "method": method, "status": status, "start_ns": end_ns - 10,
            "first_byte_ns": end_ns - 5, "end_ns": end_ns, "bytes": 100}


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
        ends = segment_ends([delivery(f"{VIDEO}3.m4s", 5, status=425), segment(3, 20),
                             segment(3, 40), delivery(f"{VIDEO}4.m4s", 60, method="HEAD")])
        self.assertEqual(ends, {3: 20})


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
        if self.path.endswith("425.m4s"):
            self.send_response(425)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", "video/mp4")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        for piece in (b"moof", b"mdat"):
            self.wfile.write(f"{len(piece):x}\r\n".encode() + piece + b"\r\n")
            self.wfile.flush()
            time.sleep(0.2)
        self.wfile.write(b"0\r\n\r\n")


class RecordingOriginTest(unittest.TestCase):
    def setUp(self):
        self.upstream = http.server.ThreadingHTTPServer(("127.0.0.1", 0), SlowSegments)
        self.thread = threading.Thread(target=self.upstream.serve_forever)
        self.thread.start()
        self.directory = pathlib.Path(tempfile.mkdtemp())

    def tearDown(self):
        self.upstream.shutdown()
        self.thread.join()
        self.upstream.server_close()

    def test_forwards_each_piece_as_it_arrives_and_records_the_request(self):
        upstream = f"127.0.0.1:{self.upstream.server_port}"
        with recording_origin(self.directory, upstream) as (base, deliveries):
            with urllib.request.urlopen(f"{base}{VIDEO}7.m4s") as response:
                started = time.monotonic()
                first = response.read(4)
                first_s = time.monotonic() - started
                rest = response.read()
            request = urllib.request.Request(f"{base}{MANIFEST_PATH}", method="HEAD")
            with urllib.request.urlopen(request) as response:
                self.assertEqual(response.headers["Date"], "Sat, 26 Dec 2026 21:00:00 GMT")
        self.assertEqual(first + rest, b"moofmdat")
        self.assertLess(first_s, 0.15)
        get, head = deliveries
        self.assertEqual((get["path"], get["status"], get["bytes"]), (f"{VIDEO}7.m4s", 200, 8))
        self.assertGreaterEqual(get["end_ns"] - get["first_byte_ns"], 150_000_000)
        self.assertEqual((head["method"], head["bytes"]), ("HEAD", 0))
        self.assertTrue((self.directory / "origin.jsonl").exists())

    def test_passes_an_early_request_status_through(self):
        upstream = f"127.0.0.1:{self.upstream.server_port}"
        with recording_origin(self.directory, upstream) as (base, deliveries):
            with self.assertRaises(urllib.error.HTTPError) as raised:
                urllib.request.urlopen(f"{base}{VIDEO}425.m4s")
        self.assertEqual(raised.exception.code, 425)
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
