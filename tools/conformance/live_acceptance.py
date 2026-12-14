#!/usr/bin/env python3
import argparse
import dataclasses
import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "evidence"))

import evidence

SEGMENT_US = 2_000_000
WINDOW_TOLERANCE_US = SEGMENT_US
SEEK_TOLERANCE_US = 2 * SEGMENT_US
SEEK_TO_LIVE_THRESHOLD_MS = 5000
EDGE_ALLOWANCE_US = SEGMENT_US + SEEK_TO_LIVE_THRESHOLD_MS * 1000
JOIN_TOLERANCE_US = SEGMENT_US
HOLD_SPAN_US = 60_000_000
HOLD_SPAN_TOLERANCE_US = 1_000_000
WINDOW_SECONDS = 20
PAUSE_PAST_WINDOW_MS = (WINDOW_SECONDS + 10) * 1000
RECOVERY_POLICIES = ("seek_to_window_start", "seek_to_live", "error")
CLOCK_SOURCES = ("auto", "manifest", "http_date", "device")
WARNING_LINE = "warning: LiveBehindWindow (8004)"
FATAL_LINE = "LUX-8004"
RUN_TIMEOUT_S = 180


@dataclasses.dataclass(frozen=True)
class Sample:
    line: int
    current_us: int
    start_us: int
    length_us: int
    latency_us: int | None
    target_us: int
    at_edge: bool

    @property
    def end_us(self):
        return self.start_us + self.length_us


@dataclasses.dataclass(frozen=True)
class Check:
    name: str
    tolerance: str
    passed: bool
    detail: str


@dataclasses.dataclass(frozen=True)
class Run:
    exit_code: int
    log: evidence.Log
    stderr: str


def samples_of(log):
    result = []
    for record in log.of_kind("live"):
        result.append(Sample(
            line=record.line,
            current_us=record.get("current_time_us"),
            start_us=record.get("window_start_us"),
            length_us=record.get("window_length_us"),
            latency_us=record.get("latency_us"),
            target_us=record.get("target_latency_us") or 0,
            at_edge=bool(record.get("at_live_edge"))))
    return tuple(result)


def event_lines(log, name):
    return tuple(record.line for record in log.of_kind("media_event")
                 if record.get("event") == name)


def samples_after(samples, line):
    return tuple(sample for sample in samples if sample.line > line)


def first_sample_after(samples, line):
    later = samples_after(samples, line)
    return later[0] if later else None


def playing_samples(log):
    playing = event_lines(log, "playing")
    if not playing:
        return ()
    return samples_after(samples_of(log), playing[0])


def format_us(value):
    return f"{value / 1e6:.3f} s"


def check_window(log, window_us):
    samples = playing_samples(log)
    if not samples:
        return Check("seekable matches the configured window",
                     f"{format_us(WINDOW_TOLERANCE_US)} (one segment)", False,
                     "no live sample after playing")
    worst = max(abs(sample.length_us - window_us) for sample in samples)
    return Check("seekable matches the configured window",
                 f"{format_us(WINDOW_TOLERANCE_US)} (one segment)",
                 worst <= WINDOW_TOLERANCE_US,
                 f"configured {format_us(window_us)}, worst difference "
                 f"{format_us(worst)} over {len(samples)} samples")


def check_join_at_edge(log):
    samples = playing_samples(log)
    if not samples:
        return Check("join lands at the live edge",
                     f"{format_us(EDGE_ALLOWANCE_US)} behind the edge", False,
                     "no live sample after playing")
    first = samples[0]
    latency = first.latency_us
    ok = first.at_edge and latency is not None and 0 <= latency <= EDGE_ALLOWANCE_US
    return Check("join lands at the live edge",
                 f"{format_us(EDGE_ALLOWANCE_US)} behind the edge", ok,
                 f"first sample at_live_edge={int(first.at_edge)}, latency "
                 f"{'unknown' if latency is None else format_us(latency)}")


def check_hold_back_join(log):
    samples = playing_samples(log)
    tolerance = f"{format_us(JOIN_TOLERANCE_US)} (one segment)"
    if not samples:
        return Check("join at the hold-back position", tolerance, False,
                     "no live sample after playing")
    first = samples[0]
    if first.latency_us is None or first.target_us <= 0:
        return Check("join at the hold-back position", tolerance, False,
                     "the first sample has no latency or no target")
    difference = abs(first.latency_us - first.target_us)
    return Check("join at the hold-back position", tolerance,
                 difference <= JOIN_TOLERANCE_US,
                 f"latency {format_us(first.latency_us)}, hold-back "
                 f"{format_us(first.target_us)}")


def check_stays_live(log):
    samples = playing_samples(log)
    tolerance = (f"at the edge for {format_us(HOLD_SPAN_US)} "
                 f"(-{format_us(HOLD_SPAN_TOLERANCE_US)}), latency within "
                 f"{format_us(EDGE_ALLOWANCE_US)} of the target")
    if not samples:
        return Check("stays at the live edge", tolerance, False,
                     "no live sample after playing")
    span = samples[-1].current_us - samples[0].current_us
    behind = [sample for sample in samples
              if not sample.at_edge or sample.latency_us is None
              or sample.latency_us > sample.target_us + EDGE_ALLOWANCE_US]
    ok = span >= HOLD_SPAN_US - HOLD_SPAN_TOLERANCE_US and not behind
    return Check("stays at the live edge", tolerance, ok,
                 f"played {format_us(span)}, {len(behind)} of {len(samples)} "
                 "samples off the edge")


def check_seek_to_window_start(log):
    tolerance = (f"0 to {format_us(SEEK_TOLERANCE_US)} after the window start")
    seeked = event_lines(log, "seeked")
    if not seeked:
        return Check("seek to the window start", tolerance, False, "no seeked event")
    sample = first_sample_after(samples_of(log), seeked[0] - 1)
    if sample is None:
        return Check("seek to the window start", tolerance, False,
                     "no live sample after the seek")
    offset = sample.current_us - sample.start_us
    return Check("seek to the window start", tolerance,
                 0 <= offset <= SEEK_TOLERANCE_US,
                 f"landed {format_us(offset)} after the window start")


def check_seek_to_live(log):
    tolerance = (f"at the edge, at most {format_us(EDGE_ALLOWANCE_US)} behind it "
                 f"(live.seek_to_live_threshold_ms={SEEK_TO_LIVE_THRESHOLD_MS} "
                 "plus one segment)")
    seeked = event_lines(log, "seeked")
    if len(seeked) < 2:
        return Check("seek to live", tolerance, False,
                     f"{len(seeked)} seeked events, two needed")
    sample = first_sample_after(samples_of(log), seeked[-1] - 1)
    if sample is None or sample.latency_us is None:
        return Check("seek to live", tolerance, False,
                     "no live sample with a latency after the seek")
    ok = sample.at_edge and 0 <= sample.latency_us <= EDGE_ALLOWANCE_US
    return Check("seek to live", tolerance, ok,
                 f"at_live_edge={int(sample.at_edge)}, latency "
                 f"{format_us(sample.latency_us)}")


def check_warning(run):
    count = run.stderr.count(WARNING_LINE)
    return Check("recovery warns with LiveBehindWindow", "at least one warning", count >= 1,
                 f"{count} warnings of {WARNING_LINE!r}")


def recovery_sample(log):
    paused = event_lines(log, "pause")
    if not paused:
        return None
    seeked = [line for line in event_lines(log, "seeked") if line > paused[0]]
    if not seeked:
        return None
    return first_sample_after(samples_of(log), seeked[0] - 1)


def check_recovery(run, policy):
    log = run.log
    if policy == "error":
        paused = event_lines(log, "pause")
        seeked_after = [line for line in event_lines(log, "seeked")
                        if paused and line > paused[0]]
        failed = FATAL_LINE in run.stderr
        ok = run.exit_code != 0 and failed and bool(paused) and not seeked_after
        return Check("recovery fails playback", "a fatal LUX-8004 error and no seek after the pause", ok,
                     f"exit code {run.exit_code}, {FATAL_LINE!r} "
                     f"{'reported' if failed else 'missing'}, {len(seeked_after)} seeks after the pause")
    sample = recovery_sample(log)
    if sample is None:
        return Check(f"recovery {policy}", "a seek and a live sample after the pause", False,
                     "no seeked event with a live sample after the pause")
    if policy == "seek_to_live":
        tolerance = f"at the edge, at most {format_us(EDGE_ALLOWANCE_US)} behind it"
        ok = (sample.at_edge and sample.latency_us is not None
              and 0 <= sample.latency_us <= EDGE_ALLOWANCE_US)
        return Check("recovery seek_to_live", tolerance, ok,
                     f"at_live_edge={int(sample.at_edge)}, latency "
                     f"{'unknown' if sample.latency_us is None else format_us(sample.latency_us)}")
    limit = SEGMENT_US + SEEK_TOLERANCE_US
    tolerance = (f"0 to {format_us(limit)} after the window start (one segment, "
                 f"plus {format_us(SEEK_TOLERANCE_US)} for a segment boundary and the moving window)")
    offset = sample.current_us - sample.start_us
    ok = 0 <= offset <= limit
    return Check("recovery seek_to_window_start", tolerance, ok,
                 f"landed {format_us(offset)} after the window start")


def steps_document(steps):
    return {"schema": 1, "steps": steps}


def join_steps(play_ms):
    return [{"do": "play"},
            {"after": {"event": "playing"}, "do": "play"},
            {"after": {"ms": play_ms}, "do": "quit"}]


def window_start_steps():
    return [{"do": "play"},
            {"after": {"event": "playing"}, "do": "play"},
            {"after": {"ms": 6000}, "do": "seek_to_window_start"},
            {"after": {"event": "seeked"}, "do": "play"},
            {"after": {"ms": 6000}, "do": "quit"}]


def seek_to_live_steps():
    return [{"do": "play"},
            {"after": {"event": "playing"}, "do": "play"},
            {"after": {"ms": 6000}, "do": "seek_to_window_start"},
            {"after": {"event": "seeked"}, "do": "play"},
            {"after": {"ms": 4000}, "do": "seek_to_live"},
            {"after": {"event": "seeked"}, "do": "play"},
            {"after": {"ms": 6000}, "do": "quit"}]


def pause_steps():
    return [{"do": "play"},
            {"after": {"event": "playing"}, "do": "play"},
            {"after": {"ms": 3000}, "do": "pause"},
            {"after": {"ms": PAUSE_PAST_WINDOW_MS}, "do": "play"},
            {"after": {"ms": 15000}, "do": "quit"}]


def hold_steps():
    return [{"do": "play"},
            {"after": {"event": "playing"}, "do": "play"},
            {"after": {"ms": int(HOLD_SPAN_US / 1000) + 2000}, "do": "quit"}]


@dataclasses.dataclass(frozen=True)
class Case:
    name: str
    steps: list
    url: str
    settings: tuple
    expects_failure: bool = False
    checks: tuple = ()


def dash_url(base_url, window_seconds):
    return f"{base_url}/livesim2/tsbd_{window_seconds}/testpic_2s/Manifest.mpd"


def base_settings(**extra):
    settings = [("live.seek_to_live_threshold_ms", str(SEEK_TO_LIVE_THRESHOLD_MS))]
    settings.extend(extra.items())
    return tuple(settings)


def dash_cases(base_url):
    url = dash_url(base_url, WINDOW_SECONDS)
    window_us = WINDOW_SECONDS * 1_000_000
    cases = []
    for source in CLOCK_SOURCES:
        cases.append(Case(
            name=f"dash-join-clock-{source}", steps=join_steps(15000), url=url,
            settings=base_settings(**{"live.clock_sync.source": source}),
            checks=(("log", check_window, window_us), ("log", check_join_at_edge, None))))
    cases.append(Case(
        name="dash-seek-to-window-start", steps=window_start_steps(), url=url,
        settings=base_settings(),
        checks=(("log", check_seek_to_window_start, None),)))
    cases.append(Case(
        name="dash-seek-to-live", steps=seek_to_live_steps(), url=url,
        settings=base_settings(), checks=(("log", check_seek_to_live, None),)))
    for policy in RECOVERY_POLICIES:
        checks = (("recovery", check_recovery, policy),)
        if policy != "error":
            checks = (("run", check_warning, None), *checks)
        cases.append(Case(
            name=f"dash-pause-past-window-{policy}", steps=pause_steps(), url=url,
            settings=base_settings(**{"live.behind_window.recovery": policy}),
            expects_failure=policy == "error", checks=checks))
    return cases


def hls_cases(url):
    return [Case(name="hls-hold-back", steps=hold_steps(), url=url,
                 settings=base_settings(),
                 checks=(("log", check_hold_back_join, None),
                         ("log", check_stays_live, None)))]


def evaluate(case, run):
    results = []
    clean_exit = run.exit_code == 0
    results.append(Check("lux-cli exit status",
                         "non-zero" if case.expects_failure else "zero",
                         clean_exit != case.expects_failure,
                         f"exit code {run.exit_code}"))
    for scope, check, argument in case.checks:
        if scope == "log":
            results.append(check(run.log, argument) if argument is not None else check(run.log))
        elif scope == "recovery":
            results.append(check(run, argument))
        else:
            results.append(check(run))
    return results


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def run_case(case, lux_cli, directory):
    directory.mkdir(parents=True, exist_ok=True)
    scenario = directory / "scenario.json"
    log_path = directory / "evidence.jsonl"
    write_json(scenario, steps_document(case.steps))
    command = [str(lux_cli), "--headless", "--evidence", str(log_path),
               "--scenario", str(scenario)]
    for key, value in case.settings:
        command.extend(["--set", f"{key}={value}"])
    command.append(case.url)
    completed = subprocess.run(command, capture_output=True, text=True,
                               timeout=RUN_TIMEOUT_S, check=False)
    (directory / "stderr.txt").write_text(completed.stderr, encoding="utf-8")
    (directory / "stdout.txt").write_text(completed.stdout, encoding="utf-8")
    log = evidence.read_log(log_path.read_text(encoding="utf-8"))
    return Run(completed.returncode, log, completed.stderr)


def report_case(case, results):
    for result in results:
        status = "passed" if result.passed else "failed"
        print(f"{case.name}: {status}: {result.name}: {result.detail} "
              f"[tolerance {result.tolerance}]")
    return all(result.passed for result in results)


def run_cases(cases, lux_cli, output_dir, selected):
    report = []
    ok = True
    for case in cases:
        if selected and case.name not in selected:
            continue
        try:
            run = run_case(case, lux_cli, output_dir / case.name)
            results = evaluate(case, run)
        except (OSError, subprocess.TimeoutExpired, evidence.EvidenceError) as error:
            results = [Check("the run completes", "no failure", False, str(error))]
        ok = report_case(case, results) and ok
        report.append({"case": case.name,
                       "checks": [dataclasses.asdict(result) for result in results]})
    output_dir.mkdir(parents=True, exist_ok=True)
    write_json(output_dir / "report.json", report)
    return ok


def parse_arguments(arguments):
    parser = argparse.ArgumentParser(prog="live_acceptance.py")
    parser.add_argument("target", choices=("dash", "hls"))
    parser.add_argument("--lux-cli", required=True, type=pathlib.Path)
    parser.add_argument("--url", required=True)
    parser.add_argument("--output-dir", required=True, type=pathlib.Path)
    parser.add_argument("--case", action="append", default=[])
    return parser.parse_args(arguments)


def main(arguments=None):
    options = parse_arguments(arguments)
    cases = dash_cases(options.url) if options.target == "dash" else hls_cases(options.url)
    names = {case.name for case in cases}
    unknown = sorted(set(options.case) - names)
    if unknown:
        print(f"unknown cases: {', '.join(unknown)}", file=sys.stderr)
        return 2
    return 0 if run_cases(cases, options.lux_cli, options.output_dir, set(options.case)) else 1


if __name__ == "__main__":
    sys.exit(main())
