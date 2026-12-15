import tempfile
import unittest
import urllib.error
import urllib.request
from pathlib import Path

import shaped_network


class FakeClock:
    def __init__(self):
        self.now = 100.0

    def __call__(self):
        return self.now


class LinkPacerTest(unittest.TestCase):
    def test_a_chunk_takes_its_size_over_the_rate(self):
        clock = FakeClock()
        pacer = shaped_network.LinkPacer(1000, clock)
        self.assertAlmostEqual(pacer.delay(500), 0.5)

    def test_chunks_queue_behind_each_other_on_one_link(self):
        clock = FakeClock()
        pacer = shaped_network.LinkPacer(1000, clock)
        self.assertAlmostEqual(pacer.delay(500), 0.5)
        self.assertAlmostEqual(pacer.delay(500), 1.0)
        clock.now += 0.75
        self.assertAlmostEqual(pacer.delay(250), 0.5)

    def test_an_idle_link_does_not_bank_credit(self):
        clock = FakeClock()
        pacer = shaped_network.LinkPacer(1000, clock)
        pacer.delay(100)
        clock.now += 60
        self.assertAlmostEqual(pacer.delay(1000), 1.0)

    def test_a_link_needs_a_positive_rate(self):
        for rate in (0, -5):
            with self.assertRaises(ValueError):
                shaped_network.LinkPacer(rate)


class ParseRangeTest(unittest.TestCase):
    def test_the_three_forms_of_a_byte_range(self):
        self.assertEqual(shaped_network.parse_range("bytes=2-5", 10), (2, 5))
        self.assertEqual(shaped_network.parse_range("bytes=4-", 10), (4, 9))
        self.assertEqual(shaped_network.parse_range("bytes=-3", 10), (7, 9))

    def test_the_end_is_clamped_to_the_file(self):
        self.assertEqual(shaped_network.parse_range("bytes=2-99", 10), (2, 9))
        self.assertEqual(shaped_network.parse_range("bytes=-99", 10), (0, 9))

    def test_an_unsatisfiable_or_malformed_range_is_refused(self):
        for header in ("bytes=10-", "bytes=5-2", "bytes=-0", "bytes=-", "items=0-1", "bytes=0-1,3-4", ""):
            self.assertIsNone(shaped_network.parse_range(header, 10), header)


class ShapedServerTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        (self.root / "clip.bin").write_bytes(bytes(range(256)) * 200)
        (self.root.parent / "outside.bin").write_bytes(b"secret")
        self.addCleanup((self.root.parent / "outside.bin").unlink)
        self.delays = []
        server = shaped_network.ShapedServer(self.root, 1e6, pause=self.delays.append)
        self.server = server.__enter__()
        self.addCleanup(server.__exit__, None, None, None)

    def fetch(self, name, headers=None):
        request = urllib.request.Request(self.server.url(name), headers=headers or {})
        with urllib.request.urlopen(request) as response:
            return response.status, dict(response.headers), response.read()

    def test_the_whole_file_is_served_in_paced_chunks(self):
        status, headers, body = self.fetch("clip.bin")
        self.assertEqual(status, 200)
        self.assertEqual(body, (self.root / "clip.bin").read_bytes())
        self.assertEqual(headers["Accept-Ranges"], "bytes")
        self.assertEqual(len(self.delays), -(-len(body) // shaped_network.CHUNK_BYTES))

    def test_a_range_is_served_as_partial_content(self):
        status, headers, body = self.fetch("clip.bin", {"Range": "bytes=300-399"})
        self.assertEqual(status, 206)
        self.assertEqual(headers["Content-Range"], "bytes 300-399/51200")
        self.assertEqual(body, (bytes(range(256)) * 200)[300:400])

    def test_a_range_past_the_end_is_refused(self):
        with self.assertRaises(urllib.error.HTTPError) as caught:
            self.fetch("clip.bin", {"Range": "bytes=60000-"})
        caught.exception.close()
        self.assertEqual(caught.exception.code, 416)

    def test_a_missing_file_and_a_path_outside_the_directory_are_not_found(self):
        for name in ("missing.bin", "../outside.bin", "..%2Foutside.bin"):
            with self.assertRaises(urllib.error.HTTPError) as caught:
                self.fetch(name)
            caught.exception.close()
            self.assertEqual(caught.exception.code, 404, name)


if __name__ == "__main__":
    unittest.main()
