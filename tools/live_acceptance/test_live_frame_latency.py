import subprocess
import unittest
from unittest.mock import patch

from live_acceptance import CheckFailed
from live_frame_latency import (HEIGHT, STREAM, WIDTH, check_live_playback,
                                check_udp_playback, frame_latencies, stamped_frame)


def presented(frame, time):
    return {"kind": "video_presented", "stream": STREAM, "frame": frame, "t": time}


class FrameStampTest(unittest.TestCase):
    def test_frame_id_and_stream_survive_the_complementary_luma_grid(self):
        frame_number = 0x01021F
        plane = stamped_frame(frame_number)
        expected = 0x80000000 | (STREAM << 24) | frame_number
        self.assertEqual(len(plane), WIDTH * HEIGHT * 3 // 2)
        levels = []
        for index in range(64):
            x = (2 * (index % 8) + 1) * WIDTH // 32
            y = (2 * (index // 8) + 1) * HEIGHT // 32
            levels.append(plane[y * WIDTH + x])
        for index, (direct, complement) in enumerate(zip(levels[:32], levels[32:])):
            bit = (expected >> (31 - index)) & 1
            self.assertEqual((direct, complement), (235, 16) if bit else (16, 235))


class FrameLatenciesTest(unittest.TestCase):
    @patch("live_frame_latency.MIN_PRESENTED_FRAMES", 2)
    def test_measures_recorded_observations_without_filling_dropped_frames(self):
        records = [{"kind": "video_dropped", "frame": 9},
                   presented(8, 900), presented(10, 1300)]
        self.assertEqual(frame_latencies(records, {8: 100, 10: 300}), [
            {"frame": 8, "source_ns": 100, "presentation_ns": 900, "latency_ns": 800},
            {"frame": 10, "source_ns": 300, "presentation_ns": 1300, "latency_ns": 1000},
        ])

    def test_rejects_unknown_or_missing_frame_stamps(self):
        for record in (presented(5, 1000), {"kind": "video_presented", "t": 1000},
                       dict(presented(3, 1000), stream=STREAM + 1)):
            with self.subTest(record=record), self.assertRaisesRegex(CheckFailed, "no source stamp"):
                frame_latencies([record], {3: 100})

    def test_rejects_duplicate_frames_and_reversed_timestamps(self):
        for second in (presented(3, 1100), presented(4, 900)):
            with self.subTest(second=second), self.assertRaisesRegex(CheckFailed, "out of order"):
                frame_latencies([presented(3, 1000), second], {3: 100, 4: 200})

    def test_rejects_different_clock_epochs(self):
        for timestamp in (99, 20_000_000_101):
            with self.subTest(timestamp=timestamp), self.assertRaisesRegex(CheckFailed, "implausible"):
                frame_latencies([presented(1, timestamp)], {1: 100})

    def test_rejects_lost_evidence(self):
        with self.assertRaisesRegex(CheckFailed, "lost records"):
            frame_latencies([{"kind": "lost", "count": 1}], {})

    def test_rejects_incomplete_measurements(self):
        with self.assertRaisesRegex(CheckFailed, "found 0"):
            frame_latencies([], {})


class PlaybackEvidenceTest(unittest.TestCase):
    def test_udp_uses_playing_event_without_adaptive_live_timeline(self):
        result = subprocess.CompletedProcess(["lux-cli"], 0)
        records = [{"kind": "media_event", "event": "playing"}]
        check_udp_playback(result, records)
        with self.assertRaisesRegex(CheckFailed, "live presentation"):
            check_live_playback(result, records)

    def test_udp_requires_playing_and_successful_exit(self):
        with self.assertRaisesRegex(CheckFailed, "did not reach playing"):
            check_udp_playback(subprocess.CompletedProcess(["lux-cli"], 0), [])
        with self.assertRaisesRegex(CheckFailed, "exited 1"):
            check_udp_playback(subprocess.CompletedProcess(["lux-cli"], 1), [
                {"kind": "media_event", "event": "playing"},
            ])
