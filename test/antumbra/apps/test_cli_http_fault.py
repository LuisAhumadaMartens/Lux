import contextlib
import http.client
import io
import pathlib
import re
import tempfile
import unittest
from unittest import mock

import cli_http_fault_test as fault_suite

FIXTURES = pathlib.Path(__file__).resolve().parents[2] / "umbra" / "demux" / "fixtures"
CMAKE = pathlib.Path(__file__).with_name("CMakeLists.txt")


def fetch(server, path, headers=None):
    connection = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=10)
    try:
        connection.request("GET", path, headers=headers or {})
        response = connection.getresponse()
        declared = response.getheader("Content-Length")
        try:
            body = response.read()
        except http.client.IncompleteRead as error:
            body = error.partial
        return response.status, response.getheaders(), body, declared
    finally:
        connection.close()


class FaultServerTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.directory.name).resolve()
        fault_suite.write_hls(self.root, FIXTURES)
        self.segment = fault_suite.SEGMENTS[0]
        self.content = (self.root / self.segment).read_bytes()

    def tearDown(self):
        self.directory.cleanup()

    def test_faults_are_consumed_in_order_per_path(self):
        faults = {f"/{self.segment}": [fault_suite.status(503), fault_suite.status(404)]}
        with fault_suite.FaultServer(self.root, faults) as server:
            statuses = [fetch(server, f"/{self.segment}")[0] for _ in range(3)]
            other = fetch(server, "/index.m3u8")[0]
            counts = server.request_counts()
        self.assertEqual(statuses, [503, 404, 200])
        self.assertEqual(other, 200)
        self.assertEqual(counts, {f"/{self.segment}": 3, "/index.m3u8": 1})

    def test_retry_after_header_is_sent_with_a_status_fault(self):
        faults = {"/index.m3u8": [fault_suite.status(429, retry_after=7)]}
        with fault_suite.FaultServer(self.root, faults) as server:
            _, headers, _, _ = fetch(server, "/index.m3u8")
        self.assertIn(("Retry-After", "7"), headers)

    def test_ranges_are_honoured_when_no_fault_applies(self):
        with fault_suite.FaultServer(self.root, {}) as server:
            status, headers, body, _ = fetch(
                server, f"/{self.segment}", {"Range": "bytes=10-19"})
        self.assertEqual(status, 206)
        self.assertEqual(body, self.content[10:20])
        self.assertIn(("Content-Range", f"bytes 10-19/{len(self.content)}"), headers)

    def test_truncated_body_is_shorter_than_its_declared_length(self):
        faults = {f"/{self.segment}": [fault_suite.truncate()]}
        with fault_suite.FaultServer(self.root, faults) as server:
            status, _, body, declared = fetch(server, f"/{self.segment}")
        self.assertEqual(status, 200)
        self.assertEqual(int(declared), len(self.content))
        self.assertEqual(body, self.content[:len(self.content) // 2])

    def test_short_content_length_declares_half_the_body(self):
        faults = {f"/{self.segment}": [fault_suite.short_length()]}
        with fault_suite.FaultServer(self.root, faults) as server:
            _, _, body, declared = fetch(server, f"/{self.segment}")
        self.assertEqual(int(declared), len(self.content) // 2)
        self.assertEqual(body, self.content[:len(self.content) // 2])

    def test_reset_and_hang_up_end_the_connection_early(self):
        faults = {f"/{self.segment}": [fault_suite.reset(), fault_suite.hang_up()]}
        with fault_suite.FaultServer(self.root, faults) as server:
            with self.assertRaises((ConnectionError, http.client.HTTPException)):
                fetch(server, f"/{self.segment}")
            with self.assertRaises((ConnectionError, http.client.HTTPException)):
                fetch(server, f"/{self.segment}")
            self.assertEqual(fetch(server, f"/{self.segment}")[3],
                             str(len(self.content)))

    def test_a_stalled_response_sends_its_head_and_waits_for_the_release(self):
        faults = {f"/{self.segment}": [fault_suite.stall()]}
        with fault_suite.FaultServer(self.root, faults) as server:
            connection = http.client.HTTPConnection(
                "127.0.0.1", server.server_port, timeout=0.3)
            try:
                connection.request("GET", f"/{self.segment}")
                response = connection.getresponse()
                self.assertEqual(response.status, 200)
                self.assertEqual(response.getheader("Content-Length"),
                                 str(len(self.content)))
                with self.assertRaises(TimeoutError):
                    response.read(1)
            finally:
                connection.close()
            self.assertEqual(fetch(server, f"/{self.segment}")[2], self.content)

    def test_a_response_stalled_midway_sends_half_of_its_body(self):
        faults = {f"/{self.segment}": [fault_suite.stall_midway()]}
        half = len(self.content) // 2
        with fault_suite.FaultServer(self.root, faults) as server:
            connection = http.client.HTTPConnection(
                "127.0.0.1", server.server_port, timeout=0.3)
            try:
                connection.request("GET", f"/{self.segment}")
                response = connection.getresponse()
                self.assertEqual(response.read(half), self.content[:half])
                with self.assertRaises(TimeoutError):
                    response.read(1)
            finally:
                connection.close()

    def test_sliced_body_arrives_complete(self):
        faults = {f"/{self.segment}": [fault_suite.slice_body()]}
        with fault_suite.FaultServer(self.root, faults) as server:
            self.assertEqual(fetch(server, f"/{self.segment}")[2], self.content)

    def test_paths_outside_the_root_are_not_found(self):
        with fault_suite.FaultServer(self.root, {}) as server:
            self.assertEqual(fetch(server, "/../CMakeLists.txt")[0], 404)
            self.assertEqual(fetch(server, "/missing.ts")[0], 404)


class OutcomeTest(unittest.TestCase):
    def check(self, scenario, returncode, stderr="", requests=None):
        return fault_suite.check_outcome(
            fault_suite.SCENARIOS[scenario], returncode, stderr, requests or {})

    def test_recovery_requires_a_clean_exit_and_the_retry(self):
        name = "hls-segment-503"
        path = f"/{fault_suite.SEGMENTS[1]}"
        self.assertEqual(self.check(name, 0, requests={path: 3}), [])
        self.assertEqual(len(self.check(name, 12, "LUX-1003", {path: 3})), 1)
        self.assertEqual(len(self.check(name, 0, requests={path: 1})), 1)

    def test_failure_requires_the_exit_status_and_catalogue_code(self):
        name = "hls-segment-404"
        requests = {f"/{fault_suite.SEGMENTS[1]}": 1}
        self.assertEqual(self.check(name, 12, "LUX-1003: failed", requests), [])
        self.assertEqual(len(self.check(name, 12, "other", requests)), 1)
        self.assertEqual(len(self.check(name, 14, "LUX-1003", requests)), 1)
        self.assertEqual(len(self.check(name, 12, "LUX-1003", {})), 1)

    def test_exact_request_counts_catch_retries_of_permanent_failures(self):
        requests = {f"/{fault_suite.SEGMENTS[1]}": 4}
        self.assertEqual(len(self.check("hls-segment-410", 12, "LUX-1003", requests)), 1)

    def test_settling_accepts_recovery_or_a_typed_error_only(self):
        name = "progressive-permanent-503"
        self.assertEqual(self.check(name, 0), [])
        self.assertEqual(self.check(name, 14, "LUX-1009: Reading the source failed"), [])
        self.assertEqual(len(self.check(name, 14, "no code")), 1)
        self.assertEqual(len(self.check(name, 1, "LUX-1009")), 1)
        self.assertEqual(len(self.check(name, -11, "LUX-1009")), 1)


class RunTest(unittest.TestCase):
    def test_a_hung_player_is_reported(self):
        scenario = fault_suite.SCENARIOS["hls-segment-503"]
        with mock.patch.object(fault_suite.subprocess, "run",
                               side_effect=fault_suite.subprocess.TimeoutExpired("p", 1)):
            problems = fault_suite.run_scenario("player", FIXTURES, scenario)
        self.assertEqual(len(problems), 1)
        self.assertIn("did not finish", problems[0])

    def test_scenario_runs_against_a_server_with_its_faults(self):
        scenario = fault_suite.SCENARIOS["hls-segment-503"]
        seen = {}

        def play(command, **keywords):
            url = command[-1]
            seen["url"] = url
            host, _, rest = url.removeprefix("http://").partition("/")
            for _ in range(3):
                connection = http.client.HTTPConnection(host, timeout=10)
                connection.request("GET", "/" + fault_suite.SEGMENTS[1])
                connection.getresponse().read()
                connection.close()
            return fault_suite.subprocess.CompletedProcess(command, 0, b"", b"")

        with mock.patch.object(fault_suite.subprocess, "run", side_effect=play):
            with tempfile.TemporaryDirectory() as directory, \
                    contextlib.chdir(directory):
                problems = fault_suite.run_scenario("player", FIXTURES, scenario)
        self.assertEqual(problems, [])
        self.assertTrue(seen["url"].endswith("/index.m3u8"))

    def test_unknown_scenarios_are_rejected(self):
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(fault_suite.main(["player", str(FIXTURES), "nope"]), 2)

    def test_refused_url_points_at_a_closed_port(self):
        url = fault_suite.refused_url()
        host, _, _ = url.removeprefix("http://").partition("/")
        connection = http.client.HTTPConnection(host, timeout=5)
        with self.assertRaises(ConnectionError):
            connection.request("GET", "/")


class RegistrationTest(unittest.TestCase):
    def test_every_scenario_has_a_ctest_and_the_reverse(self):
        text = CMAKE.read_text(encoding="utf-8")
        block = re.search(r"set\(_http_fault_scenarios\n(.*?)\)", text, re.S)
        self.assertIsNotNone(block)
        self.assertEqual(sorted(block.group(1).split()), sorted(fault_suite.SCENARIOS))


if __name__ == "__main__":
    unittest.main()
