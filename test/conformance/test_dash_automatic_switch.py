import json
import unittest

from dash_automatic_switch import FAST_BPS, FAST_RETURN, SLOW_BPS, SLOW_FIRST, check_output, video_rate
from evidence_playback import HarnessError
from evidence_testing import audio, event, presented, read, rendition, silence, skipped, state


def playback(changes=((0, 2), (14, 0), (32, 2)), *, omit=None, repeat=None, audio_gap=False,
             sink_freeze=False, extra=()):
    video = []
    sound = []

    def sink_time(pts):
        freeze = 400_000_000 if sink_freeze and pts >= 14_000_000 else 0
        return 2_000_000_000 + pts * 1000 + freeze

    for index in range(960):
        pts = round(index * 1_000_000 / 24)
        time = sink_time(pts)
        for start, rank in changes:
            if index == start * 24:
                video.append(rendition(time if index else 0, 1, rank, pts))
        if index != omit:
            frame = presented(time if index else 1, 1, index, pts=pts, stamped=False)
            video.extend([frame] * (2 if index == repeat else 1))
    for index in range(1000):
        pts = index * 40_000
        offset = 100 if audio_gap and index == 350 else 0
        sound.append(audio(sink_time(pts), 1, pts + offset, frames=1920))
    records = [*video, *sound, event(1_999_999_999, "playing"), *extra]
    records.sort(key=lambda record: json.loads(record)["t"])
    return read(*records)


class DashAutomaticSwitchTest(unittest.TestCase):
    def test_schedule_is_keyed_to_video_number_for_any_rendition(self):
        for rung in (1, 2, 4):
            for segment, expected in ((SLOW_FIRST - 1, FAST_BPS), (SLOW_FIRST, SLOW_BPS),
                                      (FAST_RETURN - 1, SLOW_BPS), (FAST_RETURN, FAST_BPS)):
                self.assertEqual(video_rate(f"BBB_720_{rung}M_video_{segment}.mp4"), expected)
        self.assertIsNone(video_rate("BBB_720_4M_video_init.mp4"))
        self.assertIsNone(video_rate(f"BBB_32k_{SLOW_FIRST}.mp4"))

    def test_accepts_presented_switches_and_startup_poster(self):
        self.assertEqual(check_output(playback()), [(0, 2), (14_000_000, 0), (32_000_000, 2)])

    def test_rejects_selection_without_recovery_on_screen(self):
        log = playback(changes=((0, 2), (14, 0)),
                       extra=(rendition(38_000_000_000, 1, 2, 40_000_000),))
        with self.assertRaisesRegex(HarnessError, "high–low–high"):
            check_output(log)

    def test_rejects_missing_or_repeated_boundary_frame(self):
        for arguments, text in (({"omit": 14 * 24}, "expected"), ({"repeat": 32 * 24}, "did not advance")):
            with self.subTest(arguments=arguments), self.assertRaisesRegex(HarnessError, text):
                check_output(playback(**arguments))

    def test_rejects_audio_discontinuity_at_switch(self):
        with self.assertRaisesRegex(HarnessError, "rendered audio jumped"):
            check_output(playback(audio_gap=True))

    def test_rejects_sink_freeze_with_contiguous_timestamps(self):
        with self.assertRaisesRegex(HarnessError, "stalled"):
            check_output(playback(sink_freeze=True))

    def test_rejects_post_start_wait_starvation_and_underrun(self):
        for record, text in ((event(2_100_000_000, "waiting"), "waiting"),
                             (state(2_100_000_000, 1, "starved"), "starved"),
                             (silence(1_999_999_999, 1), "audio sink ran dry"),
                             (skipped(16_000_000_000, 1, pts=14_000_000), "skipped frames"),
                             (silence(16_000_000_000, 1), "audio sink ran dry")):
            with self.subTest(record=record), self.assertRaisesRegex(HarnessError, text):
                check_output(playback(extra=(record,)))
