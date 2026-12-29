import json
import pathlib
import shutil
import subprocess
import tempfile
import unittest

import generate_demo


@unittest.skipUnless(shutil.which("ffmpeg") and shutil.which("ffprobe"),
                     "FFmpeg and ffprobe are required")
class DemoClipTest(unittest.TestCase):
    def assert_marker_frames(self, playlist):
        video = subprocess.run([
            "ffmpeg", "-v", "error", "-i", str(playlist),
            "-an", "-vf", "crop=2:2:318:178,format=gray", "-pix_fmt", "gray",
            "-threads", "1", "-f", "rawvideo", "-",
        ], check=True, capture_output=True)
        pixels = video.stdout[::4]
        self.assertEqual(len(pixels), 3000)
        self.assertEqual([index for index, pixel in enumerate(pixels)
                          if pixel > 200 and (index == 0 or pixels[index - 1] <= 200)],
                         list(range(0, 3000, 5)))

    def test_generated_clip_has_600_markers_and_switches_at_30_seconds(self):
        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory)
            self.assertEqual(generate_demo.generate(output, "ffmpeg"), 0)
            self.assert_marker_frames(output / "index.m3u8")
            ts = output / "ts" / "index.m3u8"
            self.assert_marker_frames(ts)
            playlist = ts.read_text(encoding="utf-8").splitlines()
            self.assertEqual(playlist[-1], "#EXT-X-ENDLIST")
            segments = [line for line in playlist if line and not line.startswith("#")]
            self.assertEqual(len(segments), 30)
            self.assertTrue(all(segment.endswith(".ts") for segment in segments))
            segment_probe = subprocess.run([
                "ffprobe", "-v", "error", "-show_entries",
                "format=format_name:stream=codec_name,sample_rate", "-of", "json",
                str(ts.parent / segments[0]),
            ], check=True, capture_output=True)
            contents = json.loads(segment_probe.stdout)
            self.assertEqual(contents["format"]["format_name"], "mpegts")
            self.assertCountEqual([stream["codec_name"] for stream in contents["streams"]],
                                  ["h264", "aac"])
            self.assertEqual([stream.get("sample_rate") for stream in contents["streams"]
                              if stream["codec_name"] == "aac"], ["48000"])
            probe = subprocess.run([
                "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                "frame=width,best_effort_timestamp_time", "-of", "json",
                str(output / "switch.m3u8"),
            ], check=True, capture_output=True)
            self.assertEqual(probe.stderr, b"")
            frames = json.loads(probe.stdout)["frames"]
            self.assertEqual([frame["width"] for frame in frames], [320] * 1500 + [640] * 1500)
            start = float(frames[0]["best_effort_timestamp_time"])
            self.assertAlmostEqual(float(frames[1500]["best_effort_timestamp_time"]) - start, 30)
