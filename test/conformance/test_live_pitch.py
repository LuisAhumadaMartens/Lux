import math
import unittest
import urllib.request

from live_pitch import FINAL_SEGMENT_RELOAD, TONE_HZ, ToneOrigin, check_pitch
from rules_audio_switch import DEVICE_FRAMES, FRAME, SAMPLE_RATE


def span(duration_us, frames=SAMPLE_RATE):
    return {"kind": "audio_rendered", "sample_rate": SAMPLE_RATE,
            "frames": frames, "duration_us": duration_us}


def capture(*frequencies):
    data = bytearray(DEVICE_FRAMES * FRAME.size)
    for frequency in frequencies:
        for frame in range(SAMPLE_RATE):
            sample = -0.1 * math.cos(math.tau * frequency * frame / SAMPLE_RATE)
            data.extend(FRAME.pack(sample, sample))
    data.extend(bytes(-len(data) % (DEVICE_FRAMES * FRAME.size)))
    return data


class LivePitchTest(unittest.TestCase):
    def setUp(self):
        self.playing = {"kind": "live", "trigger": "playing"}
        self.spans = [self.playing, span(1_000_000), span(1_030_000)]

    def test_measures_only_catch_up_frames(self):
        split = span(103_000, SAMPLE_RATE // 10)
        records = [self.playing, span(1_000_000), *([split] * 10)]
        windows = check_pitch(records, capture(500, TONE_HZ))
        self.assertEqual(windows, [(440, 440)] * 4)

    def test_does_not_join_windows_across_rate_changes(self):
        tenth = SAMPLE_RATE // 10
        records = [self.playing, span(103_000, tenth), span(800_000, 8 * tenth),
                   span(103_000, tenth)]
        with self.assertRaisesRegex(ValueError, "only 0 quarter-second windows"):
            check_pitch(records, capture(TONE_HZ))

    def test_rejects_pitch_shift_in_catch_up_frames(self):
        with self.assertRaisesRegex(ValueError, "expected 440 Hz"):
            check_pitch(self.spans, capture(TONE_HZ, TONE_HZ * 1.03))

    def test_names_the_underrun_behind_a_misaligned_capture(self):
        records = [*self.spans,
                   {"kind": "audio_silence", "pts_us": 6_000_000}]
        with self.assertRaisesRegex(ValueError, r"underran at \[6000000\] us"):
            check_pitch(records, capture(TONE_HZ, TONE_HZ, TONE_HZ))

    def test_rejects_unity_only_playback(self):
        with self.assertRaisesRegex(ValueError, "only 0 quarter-second windows"):
            check_pitch([self.playing, span(1_000_000)], capture(TONE_HZ))

class ToneOriginTest(unittest.TestCase):
    def test_releases_the_final_segment_on_a_counted_reload(self):
        with ToneOrigin([bytes(188)] * 4) as origin:
            def fetch(path):
                with urllib.request.urlopen(origin.url(path), timeout=10) as reply:
                    return reply.read().decode("latin-1")

            for _ in range(FINAL_SEGMENT_RELOAD):
                self.assertNotIn("seg.3.ts", fetch("/index.m3u8"))
            fetch("/seg.0.ts")
            for _ in range(FINAL_SEGMENT_RELOAD - 1):
                playlist = fetch("/index.m3u8")
                self.assertIn("seg.2.ts", playlist)
                self.assertNotIn("seg.3.ts", playlist)
            playlist = fetch("/index.m3u8")
            self.assertIn("seg.3.ts", playlist)
            self.assertIn("#EXT-X-ENDLIST", playlist)


if __name__ == "__main__":
    unittest.main()
