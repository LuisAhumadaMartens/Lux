import math
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

PROFILES = {
    "1080p60": {"width": 1920, "height": 1080, "rate": 60, "bitrate": "8M", "seconds": 20},
    "2160p30": {"width": 3840, "height": 2160, "rate": 30, "bitrate": "25M", "seconds": 20},
}
MEASURES = {
    "dropped-frames": "count",
    "cpu": "percent",
    "memory": "bytes",
    "peak-memory": "bytes",
}
SAMPLE_INTERVAL_S = 0.25
STEADY_STATE_FROM = 0.25
NOISE_SEED = 1
STATS_VALUE = re.compile(r"^(?P<name>[a-z_]+)=(?P<value>\S+)$", re.MULTILINE)


class ProfileError(Exception):
    pass


def fixture_name(profile):
    return f"profile-{profile}.mp4"


def ffmpeg_command(ffmpeg, profile, output):
    spec = PROFILES[profile]
    source = (f"testsrc2=size={spec['width']}x{spec['height']}:rate={spec['rate']},"
              f"noise=alls=8:allf=t:all_seed={NOISE_SEED}")
    return [
        str(ffmpeg), "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", source,
        "-t", str(spec["seconds"]), "-c:v", "libx264", "-preset", "medium", "-profile:v", "high",
        "-pix_fmt", "yuv420p", "-b:v", spec["bitrate"], "-maxrate", spec["bitrate"],
        "-bufsize", spec["bitrate"], "-g", str(spec["rate"] * 2), "-movflags", "+faststart",
        str(output)]


def generate_fixture(profile, directory, ffmpeg=None):
    target = Path(directory) / fixture_name(profile)
    if target.is_file():
        return target
    executable = ffmpeg or shutil.which("ffmpeg")
    if not executable:
        raise ProfileError("ffmpeg is needed to generate the playback profile fixtures")
    Path(directory).mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=directory) as scratch:
        partial = Path(scratch) / fixture_name(profile)
        result = subprocess.run(ffmpeg_command(executable, profile, partial),
                                capture_output=True, text=True, check=False)
        if result.returncode != 0:
            raise ProfileError(f"ffmpeg failed for {profile}: {result.stderr.strip()[-400:]}")
        partial.replace(target)
    return target


def parse_stats(output):
    return {match["name"]: match["value"] for match in STATS_VALUE.finditer(output)}


def peak_resident_bytes(usage):
    return usage.ru_maxrss if sys.platform == "darwin" else usage.ru_maxrss * 1024


def resident_bytes(pid):
    result = subprocess.run(["ps", "-o", "rss=", "-p", str(pid)],
                            capture_output=True, text=True, check=False)
    text = result.stdout.strip()
    return int(text) * 1024 if text.isdigit() else None


def run_player(executable, fixture, sampler=resident_bytes, clock=time.monotonic,
               pause=time.sleep):
    with tempfile.TemporaryFile("w+", encoding="utf-8") as output:
        process = subprocess.Popen([str(executable), "--headless", "--stats", str(fixture)],
                                   stdout=output, stderr=subprocess.DEVNULL)
        started = clock()
        samples = []
        while True:
            pid, status, usage = os.wait4(process.pid, os.WNOHANG)
            if pid:
                break
            sample = sampler(process.pid)
            if sample is not None:
                samples.append((clock() - started, sample))
            pause(SAMPLE_INTERVAL_S)
        elapsed = clock() - started
        process.returncode = os.waitstatus_to_exitcode(status)
        output.seek(0)
        text = output.read()
    if process.returncode != 0:
        raise ProfileError(f"lux-cli failed on {fixture} with status {process.returncode}")
    return {"elapsed": elapsed, "samples": samples, "usage": usage, "stats": parse_stats(text)}


def summarise(run):
    stats = run["stats"]
    for name in ("dropped_frames", "duration_seconds"):
        if name not in stats:
            raise ProfileError(f"lux-cli --stats did not print {name}")
    duration = float(stats["duration_seconds"])
    if duration <= 0:
        raise ProfileError("lux-cli reported a clip without a duration")
    usage = run["usage"]
    steady = [sample for moment, sample in run["samples"]
              if moment >= run["elapsed"] * STEADY_STATE_FROM]
    if not steady:
        raise ProfileError("the run ended before a steady-state memory sample")
    return {
        "dropped-frames": math.ceil(int(stats["dropped_frames"]) * 60.0 / duration),
        "cpu": round((usage.ru_utime + usage.ru_stime) * 100.0 / duration),
        "memory": round(statistics.median(steady)),
        "peak-memory": peak_resident_bytes(usage),
    }


def measure(executable, fixture, repetitions, runner=run_player):
    runs = [summarise(runner(executable, fixture)) for _ in range(repetitions)]
    return {name: statistics.median(run[name] for run in runs) for name in MEASURES}
