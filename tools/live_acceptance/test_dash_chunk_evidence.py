import json
import pathlib
import struct
import tempfile
import unittest

from dash_chunk_evidence import ChunkRecorder, check_presentation
from live_acceptance import CheckFailed


def box(kind, data):
    return struct.pack(">I4s", len(data) + 8, kind) + data


def fragment(ticks):
    tfdt = box(b"tfdt", struct.pack(">IQ", 1 << 24, ticks))
    return box(b"moof", box(b"traf", tfdt)) + box(b"mdat", b"sample")


class ChunkRecorderTest(unittest.TestCase):
    def test_split_and_coalesced_writes_record_actual_box_boundaries(self):
        prefix = box(b"styp", b"msdh")
        first, second, third = (fragment(ticks) for ticks in (0, 18_000, 36_000))
        chunks = []
        recorder = ChunkRecorder(chunks)
        recorder.delivered(prefix[:5], 10)
        recorder.delivered(prefix[5:] + first[:-1], 20)
        self.assertEqual(chunks, [])
        recorder.delivered(first[-1:] + second + third, 30)
        recorder.finish()
        self.assertEqual(chunks, [
            {"byte_start": len(prefix) + index * len(first),
             "byte_end": len(prefix) + (index + 1) * len(first),
             "decode_ticks": index * 18_000, "sent_ns": 30}
            for index in range(3)
        ])

    def test_does_not_accept_truncated_media_data(self):
        chunks = []
        recorder = ChunkRecorder(chunks)
        recorder.delivered(fragment(0)[:-1], 10)
        with self.assertRaisesRegex(CheckFailed, "truncated FFmpeg chunk"):
            recorder.finish()
        self.assertEqual(chunks, [])


class ChunkPresentationTest(unittest.TestCase):
    def setUp(self):
        directory = self.enterContext(tempfile.TemporaryDirectory())
        self.report = pathlib.Path(directory) / "chunks.json"
        self.response = {
            "segment": "video-6.m4s", "in_progress": True, "completion_ns": 200_000_000,
            "chunks": [
                {"byte_start": 0, "byte_end": 80, "decode_ticks": 90_000, "sent_ns": 10},
                {"byte_start": 80, "byte_end": 150, "decode_ticks": 108_000,
                 "sent_ns": 180_000_000},
            ],
        }
        self.frames = [{"frame": 30, "presentation_ns": 70},
                       {"frame": 36, "presentation_ns": 190_000_000}]

    def check(self):
        check_presentation([self.response], self.frames, "video-6.m4s", 2, 6, 30, self.report)

    def test_records_exact_frames_and_terminal_chunk_timing(self):
        self.check()
        evidence = json.loads(self.report.read_text())
        self.assertEqual(evidence["failures"], [])
        response, = evidence["responses"]
        self.assertEqual(response["completion_ns"], 200_000_000)
        self.assertEqual(response["chunks"][1], {
            **self.response["chunks"][1], "chunk": 2, "frame": 36,
            "media_us": 1_200_000, "presentation_ns": 190_000_000,
        })

    def test_fails_when_terminal_frame_is_presented_at_completion(self):
        self.frames[-1]["presentation_ns"] = self.response["completion_ns"]
        with self.assertRaisesRegex(CheckFailed, "video-6.m4s chunk 2 frame 36"):
            self.check()
        response, = json.loads(self.report.read_text())["responses"]
        self.assertEqual(response["chunks"][1]["presentation_ns"], self.response["completion_ns"])

    def test_does_not_substitute_a_later_frame_for_a_missing_first_frame(self):
        self.frames[-1]["frame"] = 37
        with self.assertRaisesRegex(CheckFailed, "chunk 2 first frame 36 was not presented"):
            self.check()

    def test_requires_every_expected_chunk(self):
        self.response["chunks"].pop()
        with self.assertRaisesRegex(CheckFailed, "delivered 1 of 2 chunks"):
            self.check()

    def test_rejects_chunks_delivered_together(self):
        self.response["chunks"][1]["sent_ns"] = self.response["chunks"][0]["sent_ns"]
        with self.assertRaisesRegex(CheckFailed, "chunk 2 was delivered without pacing"):
            self.check()
