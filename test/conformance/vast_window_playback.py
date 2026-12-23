import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

from evidence_playback import LoopbackServer


CASE_TIMEOUT = 90
SUITE = "VastWindowConformance"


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


def run_cases(test_binary, environment, server):
    skipped = False
    for name in case_names(test_binary, environment):
        tracked = ("pause", "resume")
        before = [server.get_count(name) for name in tracked]
        try:
            run = subprocess.run([test_binary, f"--gtest_filter={SUITE}.{name}"], env=environment,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                 check=False, timeout=CASE_TIMEOUT)
        except subprocess.TimeoutExpired as expired:
            print(decode(expired.stdout), end="")
            print(f"{SUITE}.{name} stalled for {CASE_TIMEOUT} seconds")
            return 1
        print(run.stdout, end="")
        if run.returncode:
            return run.returncode
        if "[  SKIPPED ]" in run.stdout:
            skipped = True
        elif name in {"PauseControlHoldsTheCreativeUntilPlay", "PreRollControlsLeaveNewContentPaused",
                      "BandPausePreservesAPendingContentPlayRequest",
                      "PostRollControlsLeaveEndedContentAtTheEnd", "ClickThroughPauseResumesOnTheFirstActivation",
                      "PlaybackKeyPausesAndResumesTheCreative"}:
            counts = [server.get_count(path) - previous for path, previous in zip(tracked, before)]
            if counts != [1, 1]:
                sys.exit(f"{name} sent {counts[0]} pause and {counts[1]} resume beacons")
    return 77 if skipped else 0


def main(test_binary, fixture_dir, adaptive_dir):
    content = "abr_baseline_160x90.mp4"
    creative = "progressive_faststart.mp4"
    beacons = ("skip", "pause", "resume", "complete", "click", "error-401", "error-403", "error-405")
    played = ("progressive_faststart.mp4", "hls-fmp4.m3u8", "dash.mpd")
    impressions = [f"started-{path}-lux-test-1" for path in played]
    unplayed = ["started-missing.mp4-lux-test-1", "started-unsupported.mp4-lux-test-1"]
    adaptive = ("hls-fmp4.m3u8", "hls-fmp4-init.mp4", "hls-fmp4-0.m4s", "hls-fmp4-1.m4s",
                "dash.mpd", "dash-init-0.mp4", "dash-0-1.m4s", "dash-0-2.m4s",
                "dash-init-1.mp4", "dash-1-1.m4s", "dash-1-2.m4s", "dash-1-3.m4s")
    with tempfile.TemporaryDirectory(prefix="lux-vast-") as temp:
        root = pathlib.Path(temp)
        for media in (content, creative):
            shutil.copyfile(pathlib.Path(fixture_dir) / media, root / media)
        for name in adaptive:
            shutil.copyfile(pathlib.Path(adaptive_dir) / name, root / name)
        for beacon in (*beacons, *impressions, *unplayed, "replaced-skip", "landing"):
            (root / beacon).touch()
        with LoopbackServer(root) as server:
            environment = dict(os.environ, LUX_VAST_TEST_ORIGIN=server.url(""))
            if sys.platform == "linux":
                environment.setdefault("SDL_AUDIO_DRIVER", "dummy")
                environment.setdefault("SDL_VIDEO_DRIVER", "offscreen")
            status = run_cases(test_binary, environment, server)
            if status:
                return status
            if missing := server.missing_gets([content, creative, *beacons, *impressions, *adaptive]):
                sys.exit(f"Desktop playback did not fetch {missing}")
            if server.missing_gets(unplayed) != sorted(unplayed):
                sys.exit("Desktop playback reported an impression for unplayed media")
            if server.missing_gets(["landing"]) != ["landing"]:
                sys.exit("Desktop playback fetched the click-through page itself")
            if not server.missing_gets(["replaced-skip"]):
                sys.exit("Desktop playback reported a skip for a replaced creative")
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
