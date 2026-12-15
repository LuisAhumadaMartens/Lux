import pathlib
import subprocess
import sys

sys.path.insert(
    0, str(pathlib.Path(__file__).resolve().parents[3] / "tools" / "conformance"))

import ll_hls_origin

SEGMENT_NAMES = tuple(f"abr_ts_baseline_160x90_{index}.ts" for index in range(4))
INITIAL_PARTS = 8
PART_INTERVAL_SECONDS = 0.5
RUN_TIMEOUT_SECONDS = 90
BACKOFF_FLOOR_SECONDS = 0.45
MINIMUM_BLOCKING_REQUESTS = 6
BASE_OPTIONS = ("--set", "hls.live.start_offset_ms=1500")
LIVE_SEGMENTS = ("/seg.7.ts", "/seg.8.ts", "/seg.9.ts")


class Scenario:
    def __init__(self, name, faults=(), options=(), check=None):
        self.name = name
        self.faults = faults
        self.options = options
        self.check = check


def first_blocking_index(playlist):
    for index, request in enumerate(playlist):
        if "_HLS_msn" in request.query:
            return index
    return None


def plain_after_first_blocking(playlist):
    start = first_blocking_index(playlist)
    if start is None:
        return []
    return [index for index, request in enumerate(playlist)
            if index > start and not request.directives()]


def fetched_once(origin):
    media = origin.media_requests()
    return [f"{path} fetched {media.count(path)} times" for path in LIVE_SEGMENTS
            if media.count(path) != 1]


def check_blocking(origin):
    playlist = origin.playlist_requests()
    problems = []
    if first_blocking_index(playlist) is None:
        return ["no blocking reload was issued"]
    plain = plain_after_first_blocking(playlist)
    if plain:
        problems.append(f"{len(plain)} polling request(s) after blocking reload "
                        "was advertised")
    targets = [(int(request.query["_HLS_msn"]), int(request.query["_HLS_part"]))
               for request in playlist if "_HLS_msn" in request.query]
    if len(targets) < MINIMUM_BLOCKING_REQUESTS:
        problems.append(f"only {len(targets)} blocking requests")
    if targets != sorted(set(targets)):
        problems.append(f"blocking targets repeat or go backwards: {targets}")
    problems += fetched_once(origin)
    return problems


def check_polling(origin):
    playlist = origin.playlist_requests()
    problems = []
    if any("_HLS_msn" in request.query for request in playlist):
        problems.append("a blocking directive was sent with blocking reload off")
    if len(playlist) < 4:
        problems.append(f"only {len(playlist)} playlist requests")
    return problems + fetched_once(origin)


def check_delta(origin):
    playlist = origin.playlist_requests()
    problems = []
    deltas = [request for request in playlist
              if request.query.get("_HLS_skip") == "YES"]
    if not deltas:
        problems.append("no delta update was requested")
    return problems + fetched_once(origin)


def check_no_delta(origin):
    playlist = origin.playlist_requests()
    problems = []
    if any("_HLS_skip" in request.query for request in playlist):
        problems.append("a delta directive was sent with delta updates off")
    if first_blocking_index(playlist) is None:
        problems.append("no blocking reload was issued")
    return problems + fetched_once(origin)


def check_missing_history(origin):
    playlist = origin.playlist_requests()
    problems = []
    plain = plain_after_first_blocking(playlist)
    if len(plain) != 1:
        problems.append(f"expected exactly one full reload, saw {len(plain)}")
        return problems + fetched_once(origin)
    if playlist[plain[0] - 1].query.get("_HLS_skip") != "YES":
        problems.append("the full reload did not follow a delta request")
    if not any(request.directives() for request in playlist[plain[0] + 1:]):
        problems.append("no directive request followed the full reload")
    return problems + fetched_once(origin)


def check_bad_request(origin):
    playlist = origin.playlist_requests()
    failed = [index for index, request in enumerate(playlist)
              if request.status == 400]
    if len(failed) != 1:
        return [f"expected one 400 reply, saw {len(failed)}"]
    problems = []
    after = playlist[failed[0] + 1:]
    if not after or after[0].directives():
        problems.append("the request after the 400 reply was not a full reload")
    if len(plain_after_first_blocking(playlist)) != 1:
        problems.append("expected exactly one full reload after the 400 reply")
    return problems + fetched_once(origin)


def check_unavailable(origin):
    playlist = origin.playlist_requests()
    failed = [index for index, request in enumerate(playlist)
              if request.status == 503]
    if len(failed) != 1:
        return [f"expected one 503 reply, saw {len(failed)}"]
    problems = []
    before, after = playlist[failed[0]], playlist[failed[0] + 1]
    if after.at - before.at < BACKOFF_FLOOR_SECONDS:
        problems.append(
            f"retry came {after.at - before.at:.3f} s after the 503 reply")
    if (after.query.get("_HLS_msn"), after.query.get("_HLS_part")) != (
            before.query.get("_HLS_msn"), before.query.get("_HLS_part")):
        problems.append("the retry did not ask for the same part")
    return problems + fetched_once(origin)


SCENARIOS = {scenario.name: scenario for scenario in (
    Scenario("blocking-reload", check=check_blocking),
    Scenario("polling", options=("--set", "hls.ll.blocking_reload=false"),
             check=check_polling),
    Scenario("delta-updates", check=check_delta),
    Scenario("no-delta-updates", options=("--set", "hls.ll.delta_updates=false"),
             check=check_no_delta),
    Scenario("missing-history",
             faults=(ll_hls_origin.Fault("delta", 1, extra_skipped=100),),
             check=check_missing_history),
    Scenario("bad-request", faults=(ll_hls_origin.Fault("blocking", 3, status=400),),
             check=check_bad_request),
    Scenario("unavailable", faults=(ll_hls_origin.Fault("blocking", 3, status=503),),
             check=check_unavailable),
)}


def run_scenario(executable, fixtures, scenario):
    segments = [(fixtures / name).read_bytes() for name in SEGMENT_NAMES]
    with ll_hls_origin.LowLatencyOrigin(segments, faults=scenario.faults) as origin:
        origin.publish(INITIAL_PARTS)
        origin.start_pacing(PART_INTERVAL_SECONDS)
        try:
            result = subprocess.run(
                [executable, "--headless", *BASE_OPTIONS, *scenario.options,
                 origin.url()],
                capture_output=True, check=False, timeout=RUN_TIMEOUT_SECONDS)
        except subprocess.TimeoutExpired:
            return [f"{scenario.name}: lux-cli did not finish within "
                    f"{RUN_TIMEOUT_SECONDS} s"]
        problems = []
        if result.returncode != 0:
            problems.append(f"expected exit 0, got {result.returncode}\n"
                            + result.stderr.decode(errors="replace"))
        problems += scenario.check(origin)
        log = "\n".join(
            f"  {request.path} {request.query} -> {request.status}"
            for request in origin.requests)
    return [f"{scenario.name}: {problem}\n{log}" for problem in problems]


def main(arguments=None):
    arguments = sys.argv[1:] if arguments is None else arguments
    executable, fixtures, names = arguments[0], pathlib.Path(arguments[1]), arguments[2:]
    unknown = [name for name in names if name not in SCENARIOS]
    if unknown:
        sys.stderr.write(f"Unknown scenarios: {', '.join(unknown)}\n")
        return 2
    problems = []
    for name in names or SCENARIOS:
        problems += run_scenario(executable, fixtures, SCENARIOS[name])
    for problem in problems:
        sys.stderr.write(problem + "\n")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
