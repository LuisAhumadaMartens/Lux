import argparse
import json
import math
import pathlib
import re
import statistics
import subprocess
import sys
import tempfile

from av_sync import SCHEMA


SAMPLE_RATE = 48000
WINDOW_SAMPLES = SAMPLE_RATE // 1000
FRAME_HEADER = re.compile(r"frame:\s*\d+\s+pts:\s*(-?\d+)\s+pts_time:\s*(\S+)")
LUMA_KEY = "lavfi.signalstats.YAVG"
PEAK_KEY = "lavfi.astats.Overall.Peak_level"


class PhoneCaptureError(Exception):
    pass


def roi(value):
    if not re.fullmatch(r"[1-9][0-9]*:[1-9][0-9]*:[0-9]+:[0-9]+", value):
        raise argparse.ArgumentTypeError("expected a crop with positive size in W:H:X:Y order")
    return value


def read_metadata(path, key):
    rows = []
    with path.open(encoding="utf-8") as source:
        for line in source:
            header = FRAME_HEADER.fullmatch(line.strip())
            name, _, value = next(source, "").strip().partition("=")
            if header is None or name != key:
                raise PhoneCaptureError(f"missing FFmpeg timestamps or {key} in {path.name}")
            pts = int(header[1])
            seconds = float(header[2])
            if not math.isfinite(seconds) or (rows and pts <= rows[-1][0]):
                raise PhoneCaptureError(f"FFmpeg timestamps must strictly increase in {path.name}")
            rows.append((pts, seconds, float(value)))
    if not rows:
        raise PhoneCaptureError(f"no FFmpeg measurements in {path.name}")
    return rows


def extract_signals(args, directory):
    ffmpeg = pathlib.Path(args.ffmpeg).resolve() if "/" in args.ffmpeg else args.ffmpeg
    common = [ffmpeg, "-nostdin", "-hide_banner", "-loglevel", "error",
              "-copyts", "-i", args.recording.resolve()]
    video_filter = (
        f"crop={args.roi}:exact=1,scale=in_range=auto:out_range=pc,format=yuv444p,"
        f"signalstats,metadata=mode=print:key={LUMA_KEY}:file=video.txt"
    )
    audio_filter = (
        f"aresample={SAMPLE_RATE},bandpass=f=1000:width_type=h:w=500,"
        f"asetnsamples=n={WINDOW_SAMPLES}:p=0,astats=metadata=1:reset=1,"
        f"ametadata=mode=print:key={PEAK_KEY}:file=audio.txt"
    )
    subprocess.run([*common, "-map", "0:v:0", "-vf", video_filter, "-f", "null", "-"],
                   check=True, cwd=directory)
    subprocess.run([*common, "-map", "0:a:0", "-af", audio_filter, "-f", "null", "-"],
                   check=True, cwd=directory)
    return (read_metadata(directory / "video.txt", LUMA_KEY),
            read_metadata(directory / "audio.txt", PEAK_KEY))


def frame_rate(video):
    intervals = [later[1] - earlier[1] for earlier, later in zip(video, video[1:])]
    interval = statistics.median(intervals) if intervals else 0
    if not 1 / 250 <= interval <= 1 / 230:
        raise PhoneCaptureError("expected original 240 fps recording timestamps")
    return 1 / interval


def capture(args, video, audio):
    rate = frame_rate(video)
    first_sample_pts = audio[0][0]
    start = min(video[0][1], first_sample_pts / SAMPLE_RATE)
    frames = []
    for _, seconds, luma in video:
        if not 0 <= luma <= 255:
            raise PhoneCaptureError("FFmpeg reported invalid video luma")
        present_ms = (seconds - start) * 1000
        frames.append({"present_ms": present_ms,
                       "media_time_ms": present_ms * args.playback_rate,
                       "luma": luma / 255})
    windows = []
    for pts, _, peak in audio:
        if not math.isfinite(peak) and peak != -math.inf:
            raise PhoneCaptureError("FFmpeg reported an invalid audio peak")
        windows.append({"sample_position": pts - first_sample_pts,
                        "level": 10 ** (min(0, peak) / 20)})
    return {
        "schema": SCHEMA,
        "metadata": {
            "capture_frame_rate_hz": rate,
            "playback_rate": args.playback_rate,
            "roi": args.roi,
        },
        "calibration": {"offset_ms": args.offset_ms, "uncertainty_ms": args.uncertainty_ms},
        "frames": frames,
        "audio": {
            "sample_rate_hz": SAMPLE_RATE,
            "first_sample_position": 0,
            "first_sample_capture_ms": (first_sample_pts / SAMPLE_RATE - start) * 1000,
            "windows": windows,
        },
    }


def main(argv=None):
    parser = argparse.ArgumentParser(description="Extract flash and beep timing from an original 240 fps recording")
    parser.add_argument("recording", type=pathlib.Path)
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--roi", type=roi, required=True, help="picture crop in W:H:X:Y order")
    parser.add_argument("--offset-ms", type=float, required=True, help="camera calibration offset")
    parser.add_argument("--uncertainty-ms", type=float, required=True, help="measurement uncertainty")
    parser.add_argument("--playback-rate", type=float, choices=(0.5, 1, 2), default=1)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args(argv)
    if not math.isfinite(args.offset_ms):
        parser.error("offset must be finite")
    if not math.isfinite(args.uncertainty_ms) or args.uncertainty_ms < 0:
        parser.error("uncertainty must be finite and non-negative")
    if args.output.resolve() == args.recording.resolve():
        parser.error("capture JSON must have a different path from the recording")
    try:
        with tempfile.TemporaryDirectory() as temporary:
            video, audio = extract_signals(args, pathlib.Path(temporary))
        report = capture(args, video, audio)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(report) + "\n", encoding="utf-8")
    except (PhoneCaptureError, OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"cannot import phone capture: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
