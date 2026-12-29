import argparse
import json
import math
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
RATE_CHANGES = (("6.5", "1.05"), ("14.5", "0.95"))


def probe_limits(windows, sample_rate):
    expected_rms = 0.1 / math.sqrt(2)
    expected_step = 0.2 * math.sin(math.pi * 1000 / sample_rate)
    gaps_ms = [
        current["capture_ms"] - previous["capture_ms"]
        - previous["frame_count"] * 1000 / sample_rate
        for previous, current in zip(windows, windows[1:])
    ]
    return {
        "minimum_rms": min(window["probe_level"] for window in windows),
        "minimum_rms_limit": expected_rms / 2,
        "maximum_sample_step": max(window["probe_max_step"] for window in windows),
        "maximum_sample_step_limit": 5 * expected_step,
        "maximum_read_delay_ms": max(0, *gaps_ms),
    }


def continuity_passes(measurement):
    return (measurement["minimum_rms"] >= measurement["minimum_rms_limit"]
            and measurement["maximum_sample_step"] <= measurement["maximum_sample_step_limit"])


def rate_change_measurements(capture):
    changes = capture["metadata"].get("rate_changes", [])
    expected = [(float(media), float(rate)) for media, rate in RATE_CHANGES]
    if [(change["media_seconds"], change["rate"]) for change in changes] != expected:
        raise ValueError("capture did not apply the scheduled playback rates")
    frames = capture["frames"]
    markers = {frame["media_time_ms"]: frame["present_ms"] for frame in frames
               if frame["luma"] >= 0.8}
    audio = capture["audio"]
    measurements = []
    for change in changes:
        at = change["capture_ms"]
        windows = [window for window in audio["windows"]
                   if at - 1500 <= window["capture_ms"] <= at + 1500]
        if (len(windows) < 2 or windows[0]["capture_ms"] > at - 1450
                or windows[-1]["capture_ms"] < at + 1450):
            raise ValueError("captured audio does not span the rate change")
        if not any(at <= present < at + 5000 for present in markers.values()):
            raise ValueError("no captured marker follows a rate change")
        measurements.append({**change, **probe_limits(windows, audio["sample_rate_hz"])})
    if changes[1]["capture_ms"] <= changes[0]["capture_ms"] + 5000:
        raise ValueError("the rate-change capture phases overlap")
    startup = capture["metadata"]["startup_capture_ms"]
    for frame in frames:
        present = frame["present_ms"]
        if any(change["capture_ms"] <= present < change["capture_ms"] + 5000
               for change in changes):
            frame["phase"] = "after_rate_change"
        elif present < startup + 5000:
            frame["phase"] = "startup"
        else:
            frame["phase"] = "steady_state"
    rates = []
    for start, end, expected_rate in ((2, 6, 1.0), (10, 14, 1.05), (18, 21, 0.95)):
        measured = (end - start) * 1000 / (markers[end * 1000] - markers[start * 1000])
        rates.append({"expected": expected_rate, "measured": measured})
    return {"transitions": measurements, "rates": rates}


def analyse_rate_changes(observations, capture, output, invocation):
    try:
        measurements = rate_change_measurements(observations)
    except (KeyError, ValueError, ZeroDivisionError) as error:
        print(f"invalid rate-change capture: {error}", file=sys.stderr)
        return 1
    capture.write_text(json.dumps(observations), encoding="utf-8")
    (output / "rate-changes.json").write_text(
        json.dumps(measurements, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(measurements), flush=True)
    result = run(invocation)
    if result != 0:
        return result
    if not all(continuity_passes(change) for change in measurements["transitions"]):
        print("captured audio failed the rate-change continuity bounds", file=sys.stderr)
        return 1
    if not all(abs(rate["measured"] - rate["expected"]) <= 0.02
               for rate in measurements["rates"]):
        print("flash spacing did not confirm the scheduled playback rates", file=sys.stderr)
        return 1
    return 0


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
    if args.rate_changes:
        duration = 22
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
        *(["--beep-ms", "100"] if rate is not None or args.rate_changes else []),
        *(["--continuity-tone", "--width", "320"] if args.rate_changes else []),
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
    if args.rate_changes:
        for media, new_rate in RATE_CHANGES:
            invocation += ["--rate-change", media, new_rate]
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
    if rate is not None or args.compare_sample_rates or args.rate_changes:
        invocation.append("--require-steady-state")
    if args.long or container == "ts" or args.compare_sample_rates or args.rate_changes:
        invocation += ["--expected-markers", str(duration - marker_lead_in)]
    if args.rate_changes:
        return analyse_rate_changes(observations, capture, output, invocation)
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
    parser.add_argument("--rate-changes", action="store_true",
                        help="Measure synchronisation and continuity through playback-rate changes")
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
    if args.rate_changes and (args.container != "mp4" or args.long or args.captions
                             or args.compare_sample_rates or args.rate is not None):
        parser.error("--rate-changes uses a dedicated short MP4 fixture")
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
