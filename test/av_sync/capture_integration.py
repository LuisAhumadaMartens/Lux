import argparse
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile


ROOT = pathlib.Path(__file__).resolve().parents[2]


def run(command, cwd=ROOT):
    return subprocess.run(command, check=False, cwd=cwd).returncode


def clip_seconds(rate):
    if rate is None:
        return 8
    return int(round(12 * max(1.0, float(rate))))


def opening_flash_is_captured(frames):
    return bool(frames) and frames[0]["media_time_ms"] < 40.0 and frames[0]["luma"] >= 0.8


def presenter_timing_is_recorded(capture):
    try:
        metadata = capture["metadata"]
        return (
            metadata["presenter_iterations"] > 0
            and metadata["presenter_frames"] == len(capture["frames"]) > 0
            and 0 <= metadata["presenter_oversleep_p95_ms"] <= metadata["presenter_oversleep_max_ms"]
            and 0 < metadata["presenter_cost_p95_ms"] <= metadata["presenter_cost_max_ms"]
        )
    except (KeyError, TypeError):
        return False


FRAMES_PER_SECOND = 25
CAPTION_SECONDS = 0.5
CAPTION_LINES = (10, 30, 50, 70)


def timestamp(seconds):
    whole = int(seconds)
    return (f"{whole // 3600:02d}:{whole % 3600 // 60:02d}:"
            f"{whole % 60 + seconds - whole:06.3f}")


def captions_webvtt(duration):
    lines = ["WEBVTT", ""]
    count = int(duration / CAPTION_SECONDS)
    for index in range(count):
        start = index * CAPTION_SECONDS
        lines += [
            f"{timestamp(start)} --> {timestamp(start + CAPTION_SECONDS)} "
            f"line:{CAPTION_LINES[index % len(CAPTION_LINES)]}% size:40%",
            f"Cue {index}",
            "",
        ]
    return "\n".join(lines)


def captions_cost_no_frames(capture, duration):
    try:
        metadata = capture["metadata"]
        return (
            metadata["caption_cues"] > 0
            and metadata["presenter_frames"] == len(capture["frames"])
            == duration * FRAMES_PER_SECOND
        )
    except (KeyError, TypeError):
        return False


def capture_clip(args, root, output, sample_rate):
    container, rate = args.container, args.rate
    marker_lead_in = 1 if args.compare_sample_rates else 0
    duration = 12 + marker_lead_in if args.compare_sample_rates else clip_seconds(rate)
    if args.long:
        duration = 600
    runner = str(pathlib.Path(args.runner).resolve())
    clip = root / f"capture.{container}"
    capture = root / "capture.json"
    report = output / "report.json"
    result = run([
        sys.executable,
        str(ROOT / "tools/av_sync/generate_clip.py"),
        str(clip),
        "--container", container,
        "--fps", "25",
        "--sample-rate", str(sample_rate),
        "--duration", str(duration),
        *(["--width", "320", "--marker-lead-in", str(marker_lead_in)]
          if args.compare_sample_rates else []),
        *(["--beep-ms", "100"] if rate is not None else []),
    ])
    if result != 0:
        return result
    invocation = []
    if sys.platform == "darwin":
        invocation.extend(["/usr/sbin/taskpolicy", "-a", "-l", "0", "-t", "0"])
    invocation.append(runner)
    if args.captions:
        (root / "captions.vtt").write_text(captions_webvtt(duration), encoding="utf-8")
        invocation += ["--captions", "captions.vtt"]
    if rate is not None:
        invocation += ["--rate", rate]
    if args.compare_sample_rates:
        invocation.append("--output-48khz")
    if args.long:
        invocation += ["--require-gpu", "--timeout", "1440"]
    result = run([*invocation, str(clip), str(capture)], cwd=root)
    if output != root and capture.exists():
        capture = pathlib.Path(shutil.move(capture, output / capture.name))
    if result != 0:
        return result
    observations = json.loads(capture.read_text(encoding="utf-8"))
    if (args.compare_sample_rates
            and observations.get("audio", {}).get("sample_rate_hz") != 48000):
        print("the comparison requires a 48 kHz capture output", file=sys.stderr)
        return 1
    if not presenter_timing_is_recorded(observations):
        print("the capture lacks valid presenter timings", file=sys.stderr)
        return 1
    if args.captions and not captions_cost_no_frames(observations, duration):
        print("captions cost presented frames or the capture lacks their metadata",
              file=sys.stderr)
        return 1
    if container == "ts" and not opening_flash_is_captured(observations["frames"]):
        print("the capture lacks the opening flash of the clip", file=sys.stderr)
        return 1
    invocation = [
        sys.executable,
        args.analyser,
        "analyse", str(capture), "--json", str(report),
        "--plot", str(output / "report.svg"), "--enforce",
    ]
    if rate is not None or args.compare_sample_rates:
        invocation.append("--require-steady-state")
    if args.long or container == "ts" or args.compare_sample_rates:
        invocation += ["--expected-markers", str(duration - marker_lead_in)]
    result = run(invocation)
    if result != 0 or rate is None:
        return result
    data = json.loads(report.read_text(encoding="utf-8"))
    if (data["metadata"].get("playback_rate") != float(rate)
            or not {"startup", "steady_state"} <= data["phases"].keys()):
        print(f"capture at {rate}x lacks rate metadata or both phases", file=sys.stderr)
        return 1
    return 0


def compare_sample_rates(args, root, output):
    phases = []
    for sample_rate in (48000, 44100):
        work = root / str(sample_rate)
        artifacts = output / str(sample_rate)
        work.mkdir()
        artifacts.mkdir(exist_ok=True)
        result = capture_clip(args, work, artifacts, sample_rate)
        if result != 0:
            return result
        report = json.loads((artifacts / "report.json").read_text(encoding="utf-8"))
        phases.append(report["phases"]["steady_state"])
    comparison = compare_steady_state(*phases)
    report = json.dumps(comparison, indent=2) + "\n"
    (output / "comparison.json").write_text(report, encoding="utf-8")
    print(report, end="")
    return int(comparison["uncertainty_exceeded"])


def compare_steady_state(control, resampled):
    control_offset = control["median_offset_ms"]
    resampled_offset = resampled["median_offset_ms"]
    difference = resampled_offset - control_offset
    uncertainty = (10.0 + control["capture_uncertainty_ms"]
                   + resampled["capture_uncertainty_ms"])
    return {
        "control_offset_ms": control_offset,
        "resampled_offset_ms": resampled_offset,
        "offset_difference_ms": difference,
        "uncertainty_ms": uncertainty,
        "uncertainty_exceeded": abs(difference) > uncertainty,
    }


def main():
    parser = argparse.ArgumentParser(description="Capture and check desktop A/V sync")
    parser.add_argument("--container", choices=("mp4", "ts"), default="mp4")
    parser.add_argument("--long", action="store_true", help="Check a ten-minute clip")
    parser.add_argument("--captions", action="store_true",
                        help="Render WebVTT captions over the video and require every frame")
    parser.add_argument("--compare-sample-rates", action="store_true",
                        help="Compare 48 kHz and 44.1 kHz input at 48 kHz output")
    parser.add_argument("--output-dir", type=pathlib.Path,
                        help="Keep the capture and reports in a new directory")
    parser.add_argument("runner")
    parser.add_argument("analyser")
    parser.add_argument("rate", nargs="?")
    args = parser.parse_intermixed_args()
    if args.long and args.rate not in ("0.5", "2.0"):
        parser.error("--long requires a playback rate of 0.5 or 2.0")
    if args.captions and (args.long or args.rate is not None):
        parser.error("--captions runs at 1.0x on the short clip")
    if args.compare_sample_rates and (args.container != "mp4" or args.long
                                      or args.captions or args.rate is not None):
        parser.error("--compare-sample-rates runs on short MP4 clips at 1.0x")
    if shutil.which("ffmpeg") is None:
        print("SKIP: ffmpeg is unavailable for A/V capture generation")
        return 77
    with tempfile.TemporaryDirectory(prefix="lux-av-sync-") as directory:
        root = pathlib.Path(directory)
        output = root
        if args.output_dir is not None:
            output = args.output_dir.resolve()
            output.mkdir(parents=True)
        if args.compare_sample_rates:
            return compare_sample_rates(args, root, output)
        return capture_clip(args, root, output, 48000)


if __name__ == "__main__":
    raise SystemExit(main())
