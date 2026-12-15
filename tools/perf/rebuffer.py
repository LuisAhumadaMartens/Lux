import statistics
import subprocess
import time
from pathlib import Path

import playback_profile
import shaped_network

STAT = "average_stalled_time_percentage"
STALLS = "average_playback_stalled_count"
PERMILLE_PER_PERCENT = 10
MIN_LINK_PERCENT = 10
MAX_LINK_PERCENT = 99
TIMEOUT_FACTOR = 20
END_TOLERANCE_S = 0.5


class RebufferError(Exception):
    pass


def link_bytes_per_second(fixture, profile, link_percent):
    seconds = playback_profile.PROFILES[profile]["seconds"]
    return Path(fixture).stat().st_size / seconds * link_percent / 100.0


def run_shaped(executable, fixture, profile, link_percent, pause=time.sleep):
    seconds = playback_profile.PROFILES[profile]["seconds"]
    rate = link_bytes_per_second(fixture, profile, link_percent)
    with shaped_network.ShapedServer(Path(fixture).parent, rate, pause=pause) as server:
        try:
            result = subprocess.run(
                [str(executable), "--headless", "--stats", server.url(Path(fixture).name)],
                capture_output=True, text=True, check=False,
                timeout=seconds * TIMEOUT_FACTOR)
        except subprocess.TimeoutExpired as error:
            raise RebufferError(f"lux-cli did not finish {fixture} over a link at "
                                f"{link_percent} % of its bitrate") from error
    if result.returncode != 0:
        raise RebufferError(f"lux-cli failed on {fixture} with status {result.returncode}: "
                            f"{result.stderr.strip()[-400:]}")
    return playback_profile.parse_stats(result.stdout)


def summarise(stats):
    for name in (STAT, STALLS, "duration_seconds", "timeupdate_last_seconds"):
        if name not in stats:
            raise RebufferError(f"lux-cli --stats did not print {name}")
    if float(stats["timeupdate_last_seconds"]) < float(stats["duration_seconds"]) - END_TOLERANCE_S:
        raise RebufferError("the shaped run ended before the end of the clip")
    if float(stats[STALLS]) <= 0:
        raise RebufferError("the shaped run never stalled, so the link was not the limit")
    return float(stats[STAT]) * PERMILLE_PER_PERCENT


def measure(executable, fixture, profile, link_percent, repetitions, runner=run_shaped):
    return statistics.median(
        summarise(runner(executable, fixture, profile, link_percent)) for _ in range(repetitions))
