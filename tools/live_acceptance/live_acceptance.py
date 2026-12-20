import argparse
import dataclasses
import json
import pathlib
import subprocess
import sys

DASH_URL = "http://127.0.0.1:8888/livesim2/tsbd_30/utc_direct-head/testpic_2s/Manifest.mpd"
DASH_LATENCY_TARGET_MS = 5000
DASH_LATENCY_MIN_MS = 3750
DASH_LATENCY_MAX_MS = 10000
DASH_LOW_LATENCY_URL = (
    "http://127.0.0.1:8888/livesim2/tsbd_30/utc_direct-head/ato_1/chunkdur_0.5/"
    f"ltgt_{DASH_LATENCY_TARGET_MS}/testpic_2s/Manifest.mpd"
)
DASH_LATENCY_WARMUP_MS = 10000
DASH_LATENCY_OBSERVATION_MS = 8000
HLS_URL = "http://127.0.0.1:8889/live/main/index.m3u8"
RTMP_URL = "rtmp://127.0.0.1:1935/live/main"
RTMPS_URL = "rtmps://127.0.0.1:1936/live/main"
RTMP_PLAY_MS = 10000
RTMP_MIN_PLAYED_US = 5000000
RTMP_MIN_PRESENTED_FRAMES = 100
WINDOW_MS = 30000
SEGMENT_MS = 2000
SEGMENT_SLACK_MS = 100
HLS_TARGET_DURATION_MS = 2000
SEEK_TO_LIVE_THRESHOLD_MS = 5000
PAUSE_MS = 40000
HOLD_MS = 60000
CLOCK_SOURCES = ("auto", "manifest", "http_date", "device")
RECOVERY_POLICIES = ("seek_to_window_start", "seek_to_live", "error")
NETWORK_ERROR_EXIT = 12
PLAYBACK_ERROR_EXITS = range(11, 15)


@dataclasses.dataclass
class Case:
    name: str
    url: str
    steps: list
    settings: dict
    check: object
    timeout_s: int
    arguments: list = dataclasses.field(default_factory=list)


class CheckFailed(Exception):
    pass


def require(condition, message):
    if not condition:
        raise CheckFailed(message)


def read_evidence(text):
    records = []
    for number, line in enumerate(text.splitlines(), start=1):
        if not line.strip():
            continue
        try:
            records.append(json.loads(line))
        except json.JSONDecodeError as error:
            raise CheckFailed(f"evidence line {number} is not JSON: {error}") from None
    return records


def live_samples(records):
    return [record for record in records if record.get("kind") == "live"]


def warnings(records):
    return [record for record in records if record.get("kind") == "warning"]


def milliseconds(value_us):
    return value_us / 1000.0


def after_playing(samples):
    for index, sample in enumerate(samples):
        if sample.get("trigger") == "playing":
            return samples[index:]
    raise CheckFailed("the evidence has no live sample at playing")


def seekable_span_ms(sample):
    require("seekable_start_us" in sample and "seekable_end_us" in sample,
            f"the sample at {sample.get('elapsed_ms')} ms has no seekable range")
    return milliseconds(sample["seekable_end_us"] - sample["seekable_start_us"])


def live_position_ms(sample):
    require("target_latency_us" in sample,
            f"the sample at {sample.get('elapsed_ms')} ms has no target latency")
    return milliseconds(sample["seekable_end_us"] - sample["target_latency_us"])


def check_window(samples, window_ms=WINDOW_MS, segment_ms=SEGMENT_MS):
    playing = after_playing(samples)
    for sample in playing:
        span = seekable_span_ms(sample)
        require(abs(span - window_ms) <= segment_ms,
                f"the seekable range spans {span:.0f} ms at {sample['elapsed_ms']} ms, "
                f"not {window_ms} ms within {segment_ms} ms")
    require(playing[-1].get("at_live_edge") is True,
            "the last sample is not at the live edge")


def seeked_samples(samples):
    return [sample for sample in samples if sample.get("trigger") == "seeked"]


def check_seek_to_live(samples, threshold_ms=SEEK_TO_LIVE_THRESHOLD_MS,
                       segment_ms=SEGMENT_MS):
    seeked = seeked_samples(samples)
    require(len(seeked) >= 2, f"expected two seeked samples, found {len(seeked)}")
    start = seeked[0]
    offset = milliseconds(start["current_time_us"] - start["seekable_start_us"])
    require(0 <= offset <= 2 * segment_ms,
            f"the seek from the window start landed {offset:.0f} ms into the window")
    live = seeked[1]
    distance = abs(milliseconds(live["current_time_us"]) - live_position_ms(live))
    require(distance <= threshold_ms,
            f"the seek to live landed {distance:.0f} ms from the live position, "
            f"more than {threshold_ms} ms")
    require(live.get("at_live_edge") is True, "the seek to live is not at the live edge")


def behind_window_warnings(records, policy, limit):
    found = [record for record in warnings(records) if record.get("name") == "LiveBehindWindow"]
    expected = "one" if limit == 1 else f"one to {limit}"
    require(1 <= len(found) <= limit,
            f"expected {expected} LiveBehindWindow warning, found {len(found)}")
    for warning in found:
        require(warning.get("code") == 8004, f"the warning code is {warning.get('code')}")
        require(warning.get("policy") == policy,
                f"the warning names policy {warning.get('policy')}, not {policy}")
        for key in ("position_ms", "window_start_ms", "destination_ms"):
            require(key in warning, f"the warning has no {key}")
    return found


def recovery_seek(records, warning):
    seeked = [sample for sample in live_samples(records)
              if sample.get("trigger") == "seeked"
              and sample["elapsed_ms"] >= warning["elapsed_ms"]]
    require(seeked, "no seek followed the warning")
    return seeked[0]


def check_recovery_warning(records, warning, policy, segment_ms):
    position = float(warning["position_ms"])
    window_start = float(warning["window_start_ms"])
    destination = float(warning["destination_ms"])
    require(position < window_start,
            f"the playhead at {position:.0f} ms was not behind the window start "
            f"at {window_start:.0f} ms")
    seeked = recovery_seek(records, warning)
    if policy == "seek_to_window_start":
        offset = destination - window_start
        require(0 <= offset <= segment_ms,
                f"the destination is {offset:.0f} ms after the window start, "
                f"not within one segment")
    else:
        distance = abs(destination - live_position_ms(seeked))
        require(distance <= segment_ms,
                f"the destination is {distance:.0f} ms from the live position")
    landed = abs(milliseconds(seeked["current_time_us"]) - destination)
    require(landed <= segment_ms,
            f"the recovery seek landed {landed:.0f} ms from its destination")
    require(seeked.get("paused") is False, "the player is paused after the recovery")


def check_recovery(records, policy, segment_ms=SEGMENT_MS + SEGMENT_SLACK_MS):
    limit = 2 if policy == "seek_to_window_start" else 1
    found = behind_window_warnings(records, policy, limit)
    for warning in found:
        check_recovery_warning(records, warning, policy, segment_ms)
    if len(found) == 2:
        first_seek = recovery_seek(records, found[0])
        require(found[1]["elapsed_ms"] > first_seek["elapsed_ms"],
                "the second warning came before the first recovery seek")


def check_recovery_error(records):
    found = [record for record in warnings(records) if record.get("name") == "LiveBehindWindow"]
    require(not found, "the error policy queued a warning")
    seeks = [sample for sample in live_samples(records)
             if sample.get("trigger") == "seeked" and sample["elapsed_ms"] > 0]
    pauses = [sample for sample in live_samples(records) if sample.get("trigger") == "pause"]
    if pauses:
        later = [sample for sample in seeks if sample["elapsed_ms"] >= pauses[0]["elapsed_ms"]]
        require(not later, "the error policy seeked after the pause")


def check_hold(samples, hold_back_ms, target_duration_ms=HLS_TARGET_DURATION_MS,
               hold_ms=HOLD_MS):
    playing = after_playing(samples)
    join = playing[0]
    require("target_latency_us" in join and "live_latency_us" in join,
            "the join sample has no latency")
    target = milliseconds(join["target_latency_us"])
    require(abs(target - hold_back_ms) <= target_duration_ms,
            f"the target latency is {target:.0f} ms, not the hold-back of {hold_back_ms} ms")
    latency = milliseconds(join["live_latency_us"])
    require(abs(latency - hold_back_ms) <= target_duration_ms,
            f"the join latency is {latency:.0f} ms, not the hold-back of {hold_back_ms} ms "
            f"within {target_duration_ms} ms")
    held = playing[-1]["elapsed_ms"] - join["elapsed_ms"]
    require(held >= hold_ms, f"the samples cover {held} ms of playback, not {hold_ms} ms")
    for sample in playing:
        require(sample.get("at_live_edge") is True,
                f"the player left the live edge at {sample['elapsed_ms']} ms")
        require(sample.get("paused") is False, f"the player paused at {sample['elapsed_ms']} ms")


def check_dash_latency(samples):
    playing = after_playing(samples)
    warmup_end_ms = playing[0]["elapsed_ms"] + DASH_LATENCY_WARMUP_MS
    settled = [sample for sample in playing
               if sample["trigger"] == "timeupdate" and sample["elapsed_ms"] >= warmup_end_ms]
    require(settled, "no DASH latency samples after warm-up")
    observed_ms = settled[-1]["elapsed_ms"] - settled[0]["elapsed_ms"]
    require(observed_ms >= DASH_LATENCY_OBSERVATION_MS,
            f"the DASH latency observation covers only {observed_ms} ms")
    for sample in playing:
        elapsed_ms = sample["elapsed_ms"]
        if settled[0]["elapsed_ms"] <= elapsed_ms <= settled[-1]["elapsed_ms"]:
            trigger = sample["trigger"]
            require(trigger not in ("pause", "seeked"),
                    f"the DASH latency observation includes {trigger} at {elapsed_ms} ms")
    for sample in settled:
        elapsed_ms = sample["elapsed_ms"]
        require(sample.get("target_latency_us") == DASH_LATENCY_TARGET_MS * 1000,
                f"the DASH target at {elapsed_ms} ms is {sample.get('target_latency_us')} us, "
                f"expected {DASH_LATENCY_TARGET_MS * 1000} us")
        require("live_latency_us" in sample, f"the DASH sample at {elapsed_ms} ms has no latency")
        latency_ms = milliseconds(sample["live_latency_us"])
        require(DASH_LATENCY_MIN_MS <= latency_ms <= DASH_LATENCY_MAX_MS,
                f"the DASH latency at {elapsed_ms} ms is {latency_ms:.1f} ms, "
                f"outside [{DASH_LATENCY_MIN_MS}, {DASH_LATENCY_MAX_MS}] ms")
        require(sample.get("paused") is False, f"the DASH player paused at {elapsed_ms} ms")
    played_ms = milliseconds(settled[-1]["current_time_us"] - settled[0]["current_time_us"])
    require(played_ms >= DASH_LATENCY_OBSERVATION_MS,
            f"the DASH playhead advanced only {played_ms:.1f} ms after warm-up")


def media_events(records, name):
    return [index for index, record in enumerate(records)
            if record.get("kind") == "media_event" and record.get("event") == name]


def check_rtmp_play(records, min_played_us=RTMP_MIN_PLAYED_US,
                    min_frames=RTMP_MIN_PRESENTED_FRAMES):
    playing = media_events(records, "playing")
    require(playing, "the stream never reached playing")
    stalls = [index for index in media_events(records, "waiting") if index > playing[0]]
    require(not stalls, f"playback stalled {len(stalls)} times after it started")
    updates = media_events(records, "timeupdate")
    require(updates, "the stream produced no timeupdate")
    played = records[updates[-1]].get("current_time_us", 0)
    require(played >= min_played_us,
            f"the playhead reached {played / 1000.0:.0f} ms, not {min_played_us / 1000.0:.0f} ms")
    frames = sum(1 for record in records if record.get("kind") == "video_presented")
    require(frames >= min_frames, f"{frames} frames were presented, not {min_frames}")
    require(any(record.get("kind") == "audio_rendered" for record in records),
            "no audio was rendered")


def check_rejected(result, records):
    require(result.returncode in PLAYBACK_ERROR_EXITS,
            f"lux-cli exited {result.returncode}, not with a playback error from "
            f"{PLAYBACK_ERROR_EXITS.start} to {PLAYBACK_ERROR_EXITS.stop - 1}")
    require(not media_events(records, "playing"), "the stream played from an untrusted server")
    require(not any(record.get("kind") == "video_presented" for record in records),
            "a frame was presented from an untrusted server")


def expect_exit(result, expected):
    require(result.returncode == expected,
            f"lux-cli exited {result.returncode}, not {expected}")


def cases(dash_url=DASH_URL, hls_url=HLS_URL, rtmp_url=RTMP_URL, rtmps_url=RTMPS_URL,
          ca_bundle=None, dash_low_latency_url=DASH_LOW_LATENCY_URL):
    found = []
    join = [{"do": "play"}, {"after": {"ms": 10000}, "do": "quit"}]
    for source in CLOCK_SOURCES:
        found.append(Case(
            name=f"dash-join-{source}", url=dash_url, steps=join,
            settings={"live.clock_sync.source": source},
            check=lambda result, records: (expect_exit(result, 0),
                                           check_window(live_samples(records))),
            timeout_s=90))
    found.append(Case(
        name="dash-low-latency", url=dash_low_latency_url,
        steps=[{"do": "play"}, {"after": {"ms": 25000}, "do": "quit"}],
        settings={"live.low_latency.enabled": "true"},
        check=lambda result, records: (expect_exit(result, 0),
                                       check_dash_latency(live_samples(records))),
        timeout_s=90))
    found.append(Case(
        name="dash-seek", url=dash_url,
        steps=[{"do": "play"},
               {"after": {"event": "playing"}, "do": "seek", "target_us": SEGMENT_MS * 1000,
                "from": "seekable_start"},
               {"after": {"event": "seeked"}, "do": "seek_to_live"},
               {"after": {"event": "seeked"}, "do": "pause"},
               {"after": {"ms": 1000}, "do": "quit"}],
        settings={},
        check=lambda result, records: (expect_exit(result, 0),
                                       check_seek_to_live(live_samples(records))),
        timeout_s=90))
    pause = [{"do": "play"},
             {"after": {"event": "playing"}, "do": "pause"},
             {"after": {"ms": PAUSE_MS}, "do": "play"},
             {"after": {"ms": 8000}, "do": "quit"}]
    for policy in RECOVERY_POLICIES:
        if policy == "error":
            check = (lambda result, records: (expect_exit(result, NETWORK_ERROR_EXIT),
                                              check_recovery_error(records)))
        else:
            check = (lambda result, records, policy=policy: (expect_exit(result, 0),
                                                             check_recovery(records, policy)))
        found.append(Case(
            name=f"dash-pause-{policy}", url=dash_url, steps=pause,
            settings={"live.behind_window.recovery": policy}, check=check, timeout_s=120))
    found.append(Case(
        name="hls-hold", url=hls_url,
        steps=[{"do": "play"}, {"after": {"ms": HOLD_MS + 5000}, "do": "quit"}],
        settings={},
        check=lambda result, records: (expect_exit(result, 0),
                                       check_hold(live_samples(records),
                                                  3 * HLS_TARGET_DURATION_MS)),
        timeout_s=150))
    found.append(Case(
        name="rtmp-play", url=rtmp_url,
        steps=[{"do": "play"}, {"after": {"ms": RTMP_PLAY_MS}, "do": "quit"}],
        settings={},
        check=lambda result, records: (expect_exit(result, 0), check_rtmp_play(records)),
        timeout_s=60))
    found.append(Case(
        name="rtmps-play", url=rtmps_url,
        steps=[{"do": "play"}, {"after": {"ms": RTMP_PLAY_MS}, "do": "quit"}],
        settings={},
        check=lambda result, records: (expect_exit(result, 0), check_rtmp_play(records)),
        timeout_s=60, arguments=["--ca-bundle", str(ca_bundle)] if ca_bundle else []))
    found.append(Case(
        name="rtmps-untrusted", url=rtmps_url,
        steps=[{"do": "play"}, {"after": {"ms": RTMP_PLAY_MS}, "do": "quit"}],
        settings={}, check=check_rejected, timeout_s=60))
    return found


def scenario_text(case):
    return json.dumps({"schema": 1, "steps": case.steps}, indent=1)


def command(lux_cli, case, scenario, evidence):
    arguments = [lux_cli, "--headless", "--scenario", str(scenario), "--evidence", str(evidence)]
    for key, value in sorted(case.settings.items()):
        arguments += ["--set", f"{key}={value}"]
    return arguments + case.arguments + [case.url]


def run_case(lux_cli, case, directory):
    directory.mkdir(parents=True, exist_ok=True)
    scenario = directory / "scenario.json"
    evidence = directory / "evidence.jsonl"
    scenario.write_text(scenario_text(case), encoding="utf-8")
    try:
        result = subprocess.run(command(lux_cli, case, scenario, evidence), capture_output=True,
                                text=True, check=False, timeout=case.timeout_s)
    except subprocess.TimeoutExpired:
        return {"case": case.name, "passed": False,
                "reason": f"lux-cli did not end within {case.timeout_s} s"}
    (directory / "stderr.txt").write_text(result.stderr, encoding="utf-8")
    try:
        text = evidence.read_text(encoding="utf-8") if evidence.exists() else ""
        case.check(result, read_evidence(text))
    except CheckFailed as failure:
        return {"case": case.name, "passed": False, "exit": result.returncode,
                "reason": str(failure)}
    return {"case": case.name, "passed": True, "exit": result.returncode}


def parse_args(argv):
    parser = argparse.ArgumentParser(description="Play live origins and check the live evidence.")
    parser.add_argument("lux_cli")
    parser.add_argument("output", type=pathlib.Path)
    parser.add_argument("--dash-url", default=DASH_URL)
    parser.add_argument("--dash-low-latency-url", default=DASH_LOW_LATENCY_URL,
                        help="URL of the livesim2 ltgt_5000 fixture")
    parser.add_argument("--hls-url", default=HLS_URL)
    parser.add_argument("--rtmp-url", default=RTMP_URL)
    parser.add_argument("--rtmps-url", default=RTMPS_URL)
    parser.add_argument("--ca-bundle", type=pathlib.Path,
                        help="PEM bundle that trusts the RTMPS origin's certificate")
    parser.add_argument("--only", action="append", default=[],
                        help="run only the named case; repeat for more")
    return parser.parse_args(argv)


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    selected = [case for case in cases(args.dash_url, args.hls_url, args.rtmp_url,
                                      args.rtmps_url, args.ca_bundle,
                                      dash_low_latency_url=args.dash_low_latency_url)
                if not args.only or case.name in args.only]
    if not selected:
        print("no case matches --only", file=sys.stderr)
        return 2
    results = [run_case(args.lux_cli, case, args.output / case.name) for case in selected]
    (args.output / "report.json").write_text(json.dumps(results, indent=1) + "\n",
                                             encoding="utf-8")
    for result in results:
        status = "pass" if result["passed"] else "FAIL"
        print(f"{status} {result['case']}" + ("" if result["passed"] else f": {result['reason']}"))
    return 0 if all(result["passed"] for result in results) else 1


if __name__ == "__main__":
    sys.exit(main())
