import contextlib
import io
import json
import pathlib
import shutil
import subprocess
import tempfile
import unittest

import av_sync
import import_phone


class ImportPhoneTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("ffmpeg"), "FFmpeg is required")
    def test_analyse_240_fps_crop_with_different_stream_start_times(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = pathlib.Path(temporary)
            movie = directory / "phone capture.mov"
            capture = directory / "capture.json"
            report = directory / "report.json"
            subprocess.run([
                "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error",
                "-f", "lavfi", "-i",
                "color=c=black:s=64x64:r=240:d=1,"
                "drawbox=x=8:y=8:w=16:h=16:c=white:t=fill:"
                "enable='between(n,24,27)+between(n,144,147)'",
                "-f", "lavfi", "-i",
                "aevalsrc=exprs='if(between(t,0.03,0.039)+between(t,0.53,0.539),"
                "0.8*sin(2*PI*1000*t),0)':s=48000:d=1",
                "-vf", "setpts=PTS+2/TB", "-af", "asetpts=PTS+2.05/TB",
                "-c:v", "libx264", "-pix_fmt", "yuv420p", "-threads", "1",
                "-c:a", "pcm_s16le", movie,
            ], check=True)
            self.assertEqual(import_phone.main([
                str(movie), str(capture), "--roi", "16:16:8:8",
                "--offset-ms", "6", "--uncertainty-ms", "5",
            ]), 0)
            data = json.loads(capture.read_text(encoding="utf-8"))
            self.assertAlmostEqual(data["metadata"]["capture_frame_rate_hz"], 240, delta=0.1)
            self.assertAlmostEqual(data["audio"]["first_sample_capture_ms"], 50, delta=0.1)
            with contextlib.redirect_stdout(io.StringIO()):
                status = av_sync.main(["analyse", str(capture), "--json", str(report),
                                       "--expected-markers", "2", "--enforce"])
            self.assertEqual(status, 0)
            result = json.loads(report.read_text(encoding="utf-8"))
            self.assertEqual(result["event_count"], 2)
            self.assertAlmostEqual(result["median_offset_ms"], 14, delta=1.0)
            self.assertEqual(result["phases"]["steady_state"]["capture_uncertainty_ms"], 5)

    def test_rejects_footage_exported_at_a_slower_frame_rate(self):
        with self.assertRaisesRegex(import_phone.PhoneCaptureError, "original 240 fps"):
            import_phone.frame_rate([(index, index / 30, 0) for index in range(30)])
