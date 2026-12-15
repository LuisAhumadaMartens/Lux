import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "evidence"))

import make_seek_scenario
import playback_profile

STATISTICS = {"average": "average_seek_latency_ms", "max": "max_seek_latency_ms"}
SEEK_COUNT = 10
SETTLE_MS = 500
SEED = 1
TAIL_SECONDS = 5


class SeekError(Exception):
    pass


def scenario_text(profile):
    span_us = (playback_profile.PROFILES[profile]["seconds"] - TAIL_SECONDS) * 1_000_000
    scenario = make_seek_scenario.make_scenario(SEED, SEEK_COUNT, span_us, settle_ms=SETTLE_MS)
    return make_seek_scenario.render(scenario)


def run_seeks(executable, fixture, profile):
    with tempfile.TemporaryDirectory() as scratch:
        scenario = Path(scratch) / "seeks.json"
        scenario.write_text(scenario_text(profile), encoding="utf-8")
        result = subprocess.run(
            [str(executable), "--headless", "--stats", "--scenario", str(scenario), str(fixture)],
            capture_output=True, text=True, check=False)
    if result.returncode != 0:
        raise SeekError(f"lux-cli failed on {fixture} with status {result.returncode}: "
                        f"{result.stderr.strip()[-400:]}")
    return playback_profile.parse_stats(result.stdout)


def summarise(stats):
    for name in ("seek_count", *STATISTICS.values()):
        if name not in stats:
            raise SeekError(f"lux-cli --stats did not print {name}")
    if int(stats["seek_count"]) != SEEK_COUNT:
        raise SeekError(f"lux-cli completed {stats['seek_count']} seeks, not {SEEK_COUNT}")
    return {name: float(stats[key]) for name, key in STATISTICS.items()}


def measure(executable, fixture, profile, repetitions, runner=run_seeks):
    runs = [summarise(runner(executable, fixture, profile)) for _ in range(repetitions)]
    return {name: statistics.median(run[name] for run in runs) for name in STATISTICS}
