import contextlib
import importlib.util
import io
import json
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

from av_sync import summarise


ROOT = pathlib.Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "capture_integration", ROOT / "test/av_sync/capture_integration.py"
)
integration = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(integration)


class CaptureIntegrationTest(unittest.TestCase):
    def test_continuity_detects_muted_samples_and_a_jump(self):
        windows = [
            {"capture_ms": index * 10, "frame_count": 480,
             "probe_level": 0.071, "probe_max_step": 0.013}
            for index in range(3)
        ]
        self.assertTrue(integration.continuity_passes(integration.probe_limits(windows, 48000)))
        for changes in ({"probe_level": 0.0}, {"probe_max_step": 0.2}):
            with self.subTest(changes=changes):
                damaged = [windows[0], {**windows[1], **changes}, windows[2]]
                self.assertFalse(integration.continuity_passes(
                    integration.probe_limits(damaged, 48000)))

    def test_sample_rate_comparison_detects_shifts_within_absolute_bounds(self):
        control_events = [
            {"phase": "steady_state", "capture_time_ms": index * 1000,
             "offset_ms": 0.0}
            for index in range(3)
        ]
        for shift in (-15.0, -12.0, 0.0, 12.0, 15.0):
            def capture_clip(_args, _work, artifacts, sample_rate):
                events = [
                    {**event, "offset_ms": shift if sample_rate == 44100 else 0.0}
                    for event in control_events
                ]
                report = summarise(events, 1.0, 50)
                self.assertFalse(report["target_exceeded"])
                self.assertFalse(report["hard_failure"])
                (artifacts / "report.json").write_text(json.dumps(report), encoding="utf-8")
                return 0

            with (self.subTest(shift=shift), tempfile.TemporaryDirectory() as directory,
                  mock.patch.object(integration, "capture_clip", side_effect=capture_clip)
                  as capture, contextlib.redirect_stdout(io.StringIO())):
                root = pathlib.Path(directory)
                result = integration.compare_sample_rates(None, root, root)
                comparison = json.loads((root / "comparison.json").read_text(encoding="utf-8"))
                self.assertEqual([call.args[-1] for call in capture.call_args_list],
                                 [48000, 44100])
                self.assertEqual(comparison["offset_difference_ms"], shift)
                self.assertEqual(comparison["uncertainty_ms"], 12.0)
                self.assertEqual(result, int(abs(shift) > 12.0))

    def invoke(self, rate=None, analyser_result=0, phases=None, container=None,
               first_frame=None, long=False, presenter_frames=1, output_dir=None,
               captions=False, caption_cues=None, frames=None, platform="linux"):
        commands = []

        def run(command, cwd=integration.ROOT):
            commands.append(command)
            if len(commands) == 2:
                self.assertEqual(cwd, pathlib.Path(command[-2]).parent)
                pathlib.Path(command[-1]).write_text(json.dumps({
                    "frames": frames or [first_frame or {"media_time_ms": 0, "luma": 1}],
                    "metadata": {
                        **({"caption_cues": caption_cues} if caption_cues is not None else {}),
                        "presenter_iterations": 20,
                        "presenter_frames": presenter_frames,
                        "presenter_oversleep_p95_ms": 0.2,
                        "presenter_oversleep_max_ms": 0.3,
                        "presenter_cost_p95_ms": 2.4,
                        "presenter_cost_max_ms": 2.4,
                    },
                }), encoding="utf-8")
            if len(commands) == 3 and rate is not None:
                report = pathlib.Path(command[command.index("--json") + 1])
                report.write_text(json.dumps({
                    "metadata": {"playback_rate": float(rate)},
                    "phases": phases if phases is not None else {
                        "startup": {}, "steady_state": {},
                    },
                }), encoding="utf-8")
                plot = pathlib.Path(command[command.index("--plot") + 1])
                plot.write_text("<svg/>", encoding="utf-8")
            return analyser_result if len(commands) == 3 else 0

        arguments = ["capture_integration.py"]
        if long:
            arguments.append("--long")
        if captions:
            arguments.append("--captions")
        arguments += ["runner", "analyser"]
        if container is not None:
            arguments += ["--container", container]
        if output_dir is not None:
            arguments += ["--output-dir", str(output_dir)]
        if rate is not None:
            arguments.append(rate)
        with (mock.patch.object(sys, "argv", arguments),
              mock.patch.object(sys, "platform", platform),
              mock.patch.object(integration.shutil, "which", return_value="ffmpeg"),
              mock.patch.object(integration, "run", side_effect=run),
              contextlib.redirect_stderr(io.StringIO())):
            result = integration.main()
        return result, commands

    def test_default_preserves_legacy_invocation(self):
        result, commands = self.invoke()
        self.assertEqual(result, 0)
        self.assertEqual(commands[0][commands[0].index("--duration") + 1], "8")
        self.assertNotIn("--beep-ms", commands[0])
        self.assertEqual(commands[1][0], str(pathlib.Path("runner").resolve()))
        self.assertNotIn("--rate", commands[1])
        self.assertIn("--enforce", commands[2])
        self.assertNotIn("--require-steady-state", commands[2])

    def test_macos_applies_timing_policy_only_to_the_capture(self):
        result, commands = self.invoke(platform="darwin")
        self.assertEqual(result, 0)
        policy = ["/usr/sbin/taskpolicy", "-a", "-l", "0", "-t", "0"]
        self.assertEqual(commands[1][:len(policy)], policy)
        self.assertEqual(commands[1][len(policy)], str(pathlib.Path("runner").resolve()))
        self.assertEqual(commands[0][0], sys.executable)
        self.assertEqual(commands[2][0], sys.executable)

    def test_captions_require_every_frame_of_the_clip(self):
        every_frame = [{"media_time_ms": index * 40, "luma": 1} for index in range(200)]
        result, commands = self.invoke(
            captions=True, caption_cues=16, presenter_frames=200, frames=every_frame)
        self.assertEqual(result, 0)
        self.assertEqual(commands[1][1:3], ["--captions", "captions.vtt"])
        for lost in (every_frame[:-1], every_frame + every_frame[:1]):
            with self.subTest(frames=len(lost)):
                result, commands = self.invoke(
                    captions=True, caption_cues=16, presenter_frames=len(lost),
                    frames=lost)
                self.assertEqual(result, 1)
                self.assertEqual(len(commands), 2)

    def test_captions_require_cue_metadata(self):
        every_frame = [{"media_time_ms": index * 40, "luma": 1} for index in range(200)]
        for cues in (None, 0):
            with self.subTest(cues=cues):
                result, _ = self.invoke(
                    captions=True, caption_cues=cues, presenter_frames=200,
                    frames=every_frame)
                self.assertEqual(result, 1)

    def test_captions_run_only_the_short_clip_at_unit_rate(self):
        for rate, long in (("0.5", False), ("2.0", True)):
            with self.subTest(rate=rate), self.assertRaises(SystemExit) as error:
                self.invoke(rate, captions=True, long=long)
            self.assertEqual(error.exception.code, 2)

    def test_caption_file_covers_the_clip_with_valid_timestamps(self):
        lines = integration.captions_webvtt(8).split("\n")
        self.assertEqual(lines[0], "WEBVTT")
        timings = [line for line in lines if "-->" in line]
        self.assertEqual(len(timings), 16)
        self.assertTrue(timings[0].startswith("00:00:00.000 --> 00:00:00.500 line:10%"))
        self.assertTrue(timings[-1].startswith("00:00:07.500 --> 00:00:08.000 line:70%"))

    def test_presenter_frame_count_must_match_observations(self):
        result, commands = self.invoke(presenter_frames=2)
        self.assertEqual(result, 1)
        self.assertEqual(len(commands), 2)

    def test_missing_presenter_timing_is_rejected(self):
        self.assertFalse(integration.presenter_timing_is_recorded({"metadata": {}}))

    def test_explicit_rates_require_complete_enforced_capture(self):
        for rate, duration in (("0.5", "12"), ("1.5", "18"), ("2.0", "24")):
            with self.subTest(rate=rate):
                result, commands = self.invoke(rate)
                self.assertEqual(result, 0)
                self.assertEqual(commands[0][commands[0].index("--duration") + 1],
                                 duration)
                self.assertEqual(commands[0][commands[0].index("--beep-ms") + 1], "100")
                self.assertEqual(commands[1][1:3], ["--rate", rate])
                self.assertIn("--enforce", commands[2])
                self.assertIn("--require-steady-state", commands[2])
                self.assertEqual(self.invoke(rate, analyser_result=1)[0], 1)
                self.assertEqual(self.invoke(rate, phases={"startup": {}})[0], 1)

    def test_mpeg_ts_requires_the_opening_flash_and_every_marker(self):
        opening = {"media_time_ms": 21.333, "luma": 1.0}
        result, commands = self.invoke("2.0", container="ts", first_frame=opening)
        self.assertEqual(result, 0)
        self.assertEqual(commands[0][commands[0].index("--container") + 1], "ts")
        self.assertTrue(commands[0][2].endswith(".ts"))
        self.assertEqual(commands[2][commands[2].index("--expected-markers") + 1], "24")
        for lost in ({"media_time_ms": 61.333, "luma": 0.5},
                     {"media_time_ms": 1021.333, "luma": 1.0}):
            with self.subTest(first_frame=lost):
                result, commands = self.invoke(container="ts", first_frame=lost)
                self.assertEqual(result, 1)
                self.assertEqual(len(commands), 2)

    def test_ten_minute_capture_requires_gpu_and_all_markers_at_each_rate(self):
        for rate in ("0.5", "2.0"):
            with self.subTest(rate=rate):
                result, (generator, runner, analyser) = self.invoke(rate, long=True)
                self.assertEqual(result, 0)
                self.assertEqual(generator[generator.index("--duration") + 1], "600")
                self.assertEqual(generator[generator.index("--beep-ms") + 1], "100")
                self.assertEqual(runner[1:-2], [
                    "--rate", rate, "--require-gpu", "--timeout", "1440",
                ])
                self.assertIn("--enforce", analyser)
                self.assertIn("--require-steady-state", analyser)
                self.assertEqual(analyser[analyser.index("--expected-markers") + 1], "600")
                self.assertEqual(self.invoke(rate, analyser_result=1, long=True)[0], 1)

    def test_ten_minute_capture_requires_a_supported_rate(self):
        for rate in (None, "1.5"):
            with self.subTest(rate=rate), self.assertRaises(SystemExit) as error:
                self.invoke(rate, long=True)
            self.assertEqual(error.exception.code, 2)

    def test_requested_artifacts_survive_a_failed_timing_gate(self):
        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory) / "half-speed"
            result, (generator, runner, analyser) = self.invoke(
                "0.5", analyser_result=1, long=True, output_dir=output)
            self.assertEqual(result, 1)
            self.assertEqual({path.name for path in output.iterdir()},
                             {"capture.json", "report.json", "report.svg"})
            self.assertFalse(pathlib.Path(generator[2]).parent.exists())
            self.assertNotEqual(pathlib.Path(runner[-1]), output / "capture.json")
            self.assertEqual(pathlib.Path(analyser[3]), output.resolve() / "capture.json")

    def test_container_defaults_to_mp4_and_rejects_unknown_values(self):
        _, commands = self.invoke()
        self.assertEqual(commands[0][commands[0].index("--container") + 1], "mp4")
        self.assertNotIn("--expected-markers", commands[2])
        for container in ("webm", "mkv"):
            with self.subTest(container=container), self.assertRaises(SystemExit) as error:
                self.invoke(container=container)
            self.assertEqual(error.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
