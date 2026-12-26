import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

from evidence_playback import LoopbackServer


CASE_TIMEOUT = 90
SUITE = "VastWindowConformance"
RESULT_DIR = "LUX_AD_RESULTS_DIR"
PROFILE = "window"
SCENARIO_CASES = {
    "canary": ("CanaryOverlayOverTheAdIsDetected",),
    "skip": ("SkipsAtTheOffsetAndRestoresTheContentPlayhead", "MouseOnSkipEndsTheCreativeWithoutOpeningAnything"),
    "learn-more": ("MouseOnLearnMoreOpensTheClickThroughAndPauses", "KeyboardOnLearnMoreOpensTheClickThrough",
                   "ClickThroughPauseResumesOnTheFirstActivation"),
    "keyboard": ("KeyboardOnSkipEndsTheCreativeWithoutOpeningAnything", "KeyboardOnLearnMoreOpensTheClickThrough",
                 "FocusMovesToSkipAndReturnsToPlayPause", "EscapeDuringACreativeNeitherSkipsNorOpens"),
    "shortcut": ("PlaybackKeyPausesAndResumesTheCreative", "SeekAndVolumeKeysDoNothingDuringACreative",
                 "MuteKeyAndControlLeaveTheCreativePlaying"),
    "controls": ("PauseControlHoldsTheCreativeUntilPlay", "PreRollControlsLeaveNewContentPaused",
                 "BandPausePreservesAPendingContentPlayRequest", "PostRollControlsLeaveEndedContentAtTheEnd",
                 "MuteKeyAndControlLeaveTheCreativePlaying"),
    "breaks": ("VmapPlaysThePreMidAndPostRollsAroundTheContent", "VmapForwardSeekPlaysTheLastCrossedBreak",
               "VmapForwardSeekFollowsTheSkippedBreakSetting", "VmapPreRollWaitsForPlay",
               "VmapAdTagBreakReportsAnErrorAndContentPlaysOn", "VmapScheduleEndsWithItsSource"),
    "pod": ("PlaysEachCreativeOfAPodBeforeTheContent",),
    "fullscreen": ("FullscreenDuringABreakResizesTheAdAndItsControls",),
    "resize": ("FullscreenDuringABreakResizesTheAdAndItsControls",),
}
PAUSING_CASES = {"PauseControlHoldsTheCreativeUntilPlay", "PreRollControlsLeaveNewContentPaused",
                 "BandPausePreservesAPendingContentPlayRequest", "PostRollControlsLeaveEndedContentAtTheEnd",
                 "ClickThroughPauseResumesOnTheFirstActivation", "PlaybackKeyPausesAndResumesTheCreative"}


SCHEDULE_CONTENT = (pathlib.Path(__file__).resolve().parents[1]
                    / "fixtures/web/av_sync/flash_beep_vp9_vorbis.webm")
BREAK_BEACONS = ("breakstart", "breakend", "vmap-error-900", "never-requested")
CASE_BEACONS = {
    **{name: {"pause": 1, "resume": 1} for name in PAUSING_CASES},
    "VmapPlaysThePreMidAndPostRollsAroundTheContent": {"breakstart": 3, "breakend": 3},
    "VmapAdTagBreakReportsAnErrorAndContentPlaysOn": {"breakstart": 0, "breakend": 1, "vmap-error-900": 1,
                                                      "never-requested": 0},
}


def decode(output):
    if output is None:
        return ""
    return output if isinstance(output, str) else output.decode("utf-8", "replace")


def case_names(test_binary, environment):
    listing = subprocess.run([test_binary, f"--gtest_filter={SUITE}.*", "--gtest_list_tests"],
                             env=environment, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, check=False, timeout=CASE_TIMEOUT)
    names = [line.strip() for line in listing.stdout.splitlines() if line.startswith("  ")]
    if listing.returncode or not names:
        print(listing.stdout, end="")
        sys.exit(f"Could not list the {SUITE} cases")
    return names


def run_case(name, test_binary, environment, server):
    expected = CASE_BEACONS.get(name, {})
    before = {path: server.get_count(path) for path in expected}
    try:
        run = subprocess.run([test_binary, f"--gtest_filter={SUITE}.{name}"], env=environment,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                             check=False, timeout=CASE_TIMEOUT)
    except subprocess.TimeoutExpired as expired:
        print(decode(expired.stdout), end="")
        print(f"{SUITE}.{name} stalled for {CASE_TIMEOUT} seconds")
        return "failed"
    print(run.stdout, end="")
    if run.returncode:
        return "failed"
    if "[  SKIPPED ]" in run.stdout:
        return "not-run"
    sent = {path: server.get_count(path) - previous for path, previous in before.items()}
    if sent != expected:
        print(f"{name} sent the beacons {sent}, not {expected}")
        return "failed"
    return "passed"


def run_cases(test_binary, environment, server):
    return {name: run_case(name, test_binary, environment, server)
            for name in case_names(test_binary, environment)}


def scenario_status(statuses):
    if "failed" in statuses:
        return "failed"
    if statuses and all(status == "passed" for status in statuses):
        return "passed"
    return "not-run"


def result_report(cases, platform, environment, fetch_log):
    missing = sorted({name for names in SCENARIO_CASES.values() for name in names} - cases.keys())
    if missing:
        sys.exit(f"The {SUITE} suite has no case {', '.join(missing)}")
    return {
        "schema": 1,
        "browser": "desktop-window",
        "version": None,
        "platform": platform,
        "commit": environment.get("GITHUB_SHA"),
        "runId": environment.get("GITHUB_RUN_ID"),
        "runAttempt": environment.get("GITHUB_RUN_ATTEMPT"),
        "results": [{"profile": PROFILE, "scenario": scenario,
                     "status": scenario_status([*(cases[name] for name in names), fetch_log] if names else [])}
                    for scenario, names in SCENARIO_CASES.items()],
    }


def write_report(directory, report):
    path = pathlib.Path(directory)
    path.mkdir(parents=True, exist_ok=True)
    name = f"{report['browser']}-{report['platform']}.json"
    (path / name).write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


def fetch_failure(server, content, creative, beacons, impressions, unplayed, adaptive):
    if missing := server.missing_gets([content, creative, *beacons, *impressions, *adaptive]):
        return f"Desktop playback did not fetch {missing}"
    if server.missing_gets(unplayed) != sorted(unplayed):
        return "Desktop playback reported an impression for unplayed media"
    if server.missing_gets(["landing"]) != ["landing"]:
        return "Desktop playback fetched the click-through page itself"
    if not server.missing_gets(["replaced-skip"]):
        return "Desktop playback reported a skip for a replaced creative"
    return None


def main(test_binary, fixture_dir, adaptive_dir):
    content = "abr_baseline_160x90.mp4"
    creative = "progressive_faststart.mp4"
    square_creative = "colour_sdr_bt709.mp4"
    beacons = ("skip", "pause", "resume", "complete", "click", "error-401", "error-403", "error-405")
    played = ("progressive_faststart.mp4", "hls-fmp4.m3u8", "dash.mpd")
    impressions = [f"started-{path}-lux-test-1" for path in played]
    unplayed = ["started-missing.mp4-lux-test-1", "started-unsupported.mp4-lux-test-1"]
    adaptive = ("hls-fmp4.m3u8", "hls-fmp4-init.mp4", "hls-fmp4-0.m4s", "hls-fmp4-1.m4s",
                "dash.mpd", "dash-init-0.mp4", "dash-0-1.m4s", "dash-0-2.m4s",
                "dash-init-1.mp4", "dash-1-1.m4s", "dash-1-2.m4s", "dash-1-3.m4s")
    with tempfile.TemporaryDirectory(prefix="lux-vast-") as temp:
        root = pathlib.Path(temp)
        for media in (content, creative, square_creative):
            shutil.copyfile(pathlib.Path(fixture_dir) / media, root / media)
        for name in adaptive:
            shutil.copyfile(pathlib.Path(adaptive_dir) / name, root / name)
        shutil.copyfile(SCHEDULE_CONTENT, root / SCHEDULE_CONTENT.name)
        for beacon in (*beacons, *impressions, *unplayed, *BREAK_BEACONS, "replaced-skip", "landing"):
            (root / beacon).touch()
        with LoopbackServer(root) as server:
            environment = dict(os.environ, LUX_VAST_TEST_ORIGIN=server.url(""))
            if sys.platform == "linux":
                environment.setdefault("SDL_AUDIO_DRIVER", "dummy")
                environment.setdefault("SDL_VIDEO_DRIVER", "offscreen")
            cases = run_cases(test_binary, environment, server)
            failed = [name for name, status in cases.items() if status == "failed"]
            skipped = "not-run" in cases.values()
            failure = None
            fetch_log = "not-run"
            if not failed and not skipped:
                failure = fetch_failure(server, content, creative, beacons, impressions, unplayed, adaptive)
                fetch_log = "failed" if failure else "passed"
            if directory := os.environ.get(RESULT_DIR):
                write_report(directory, result_report(cases, sys.platform, os.environ, fetch_log))
            if failed:
                print(f"Failed {SUITE} cases: {', '.join(failed)}")
                return 1
            if failure:
                sys.exit(failure)
            if skipped:
                return 77
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
