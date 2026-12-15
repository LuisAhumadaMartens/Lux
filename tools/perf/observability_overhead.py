import argparse
import json
import math
import statistics
import subprocess
import sys
from pathlib import Path

ENABLED_BUDGET_PERCENT = 3.0
DEFAULT_REPETITIONS = 20
DEFAULT_MIN_TIME = "0.2s"
BENCHMARK_DIRECTORY = Path("test") / "umbra" / "observability"

DISABLED_EXECUTABLE = "trace_disabled_benchmark"
DISABLED_BASELINE = "NoObservabilityBaseline"
DISABLED_CANDIDATE = "RuntimeDisabledObservability"

ENABLED_EXECUTABLE = "trace_enabled_benchmark"
ENABLED_BASELINE = "TraceCaptureDisabledReference"
ENABLED_CANDIDATE = "TraceCaptureEnabled"


class ReportError(Exception):
    pass


def unit_bytes(name):
    _, _, argument = name.partition("/")
    if not argument.isdigit():
        raise ReportError(f"benchmark {name!r} has no byte-size argument")
    return int(argument)


def load_samples(document):
    samples = {}
    for entry in document.get("benchmarks", []):
        if entry.get("run_type") != "iteration":
            continue
        if entry.get("time_unit") != "ns":
            raise ReportError(
                f"{entry.get('name')!r} reports in {entry.get('time_unit')!r},"
                " expected ns")
        samples.setdefault(entry["name"], []).append(float(entry["cpu_time"]))
    return samples


def summarise(values):
    if len(values) < 2:
        raise ReportError("each benchmark needs at least two repetitions")
    return {
        "repetitions": len(values),
        "mean_ns": statistics.fmean(values),
        "median_ns": statistics.median(values),
        "stddev_ns": statistics.stdev(values),
        "min_ns": min(values),
        "max_ns": max(values),
    }


def pair_by_size(samples, baseline, candidate):
    sizes = sorted({unit_bytes(name) for name in samples
                    if name.partition("/")[0] in (baseline, candidate)})
    pairs = []
    for size in sizes:
        missing = [label for label in (baseline, candidate)
                   if f"{label}/{size}" not in samples]
        if missing:
            raise ReportError(
                f"no results for {', '.join(missing)} at {size} bytes")
        pairs.append((size, summarise(samples[f"{baseline}/{size}"]),
                      summarise(samples[f"{candidate}/{size}"])))
    if not pairs:
        raise ReportError(f"no results for {baseline} and {candidate}")
    return pairs


def compare(size, baseline, candidate):
    delta = candidate["mean_ns"] - baseline["mean_ns"]
    noise = max(baseline["stddev_ns"], candidate["stddev_ns"])
    return {
        "unit_bytes": size,
        "baseline": baseline,
        "candidate": candidate,
        "delta_ns": delta,
        "overhead_percent": 100.0 * delta / baseline["mean_ns"],
        "noise_ns": noise,
        "noise_percent": 100.0 * noise / baseline["mean_ns"],
        "within_noise": abs(delta) <= noise,
    }


def disabled_section(samples):
    rows = [compare(size, base, cand) for size, base, cand in pair_by_size(
        samples, DISABLED_BASELINE, DISABLED_CANDIDATE)]
    return {
        "baseline": DISABLED_BASELINE,
        "candidate": DISABLED_CANDIDATE,
        "criterion": "mean overhead within one standard deviation of the "
                     "noisier run (benchmark noise)",
        "rows": rows,
        "met": all(row["within_noise"] for row in rows),
    }


def enabled_section(samples):
    rows = [compare(size, base, cand) for size, base, cand in pair_by_size(
        samples, ENABLED_BASELINE, ENABLED_CANDIDATE)]
    reference = max(rows, key=lambda row: row["unit_bytes"])
    for row in rows:
        row["gated"] = row is reference
    return {
        "baseline": ENABLED_BASELINE,
        "candidate": ENABLED_CANDIDATE,
        "criterion": f"enabled tracing at or below {ENABLED_BUDGET_PERCENT}% "
                     "CPU time on the reference unit",
        "budget_percent": ENABLED_BUDGET_PERCENT,
        "rows": rows,
        "met": reference["overhead_percent"] <= ENABLED_BUDGET_PERCENT,
        "conclusive": reference["noise_percent"] <= ENABLED_BUDGET_PERCENT,
    }


def context_of(document):
    context = document.get("context", {})
    keys = ("host_name", "num_cpus", "mhz_per_cpu", "cpu_scaling_enabled",
            "library_version", "library_build_type", "load_avg", "date")
    return {key: context[key] for key in keys if key in context}


def build_report(disabled_document, enabled_document, settings):
    disabled_context = context_of(disabled_document)
    enabled_context = context_of(enabled_document)
    warnings = []
    for label, context in (("disabled", disabled_context),
                           ("enabled", enabled_context)):
        if context.get("library_build_type") == "debug":
            warnings.append(
                f"the {label} benchmark was built without optimisation;"
                " its numbers are not a reference")
        if context.get("cpu_scaling_enabled"):
            warnings.append(
                f"CPU frequency scaling was on during the {label} run")
    return {
        "schema": 1,
        "settings": settings,
        "context": {"disabled": disabled_context, "enabled": enabled_context},
        "warnings": warnings,
        "disabled": disabled_section(load_samples(disabled_document)),
        "enabled": enabled_section(load_samples(enabled_document)),
    }


def verdict(section):
    if not section["met"]:
        return "not met"
    if not section.get("conclusive", True):
        return "inconclusive, noise above the budget"
    return "met"


def passed(section):
    return section["met"] and section.get("conclusive", True)


def table_rows(section):
    lines = []
    for row in section["rows"]:
        lines.append(
            "| {size} | {base:.1f} | {cand:.1f} | {delta:+.1f} | {pct:+.2f} |"
            " {noise:.1f} ({noise_pct:.2f}%) |".format(
                size=row["unit_bytes"],
                base=row["baseline"]["mean_ns"],
                cand=row["candidate"]["mean_ns"],
                delta=row["delta_ns"],
                pct=row["overhead_percent"],
                noise=row["noise_ns"],
                noise_pct=row["noise_percent"]))
    return lines


def render_markdown(report):
    settings = report["settings"]
    disabled = report["disabled"]
    enabled = report["enabled"]
    header = ("| Unit bytes | Baseline mean (ns) | Candidate mean (ns) |"
              " Delta (ns) | Overhead (%) | Noise (ns) |")
    divider = "|---:|---:|---:|---:|---:|---:|"
    lines = [
        "# Observability overhead report",
        "",
        "Workload: a byte-mixing parse unit with one trace scope, one counter"
        " and one rate-limited verbose log per unit",
        f"({settings['repetitions']} repetitions of at least"
        f" {settings['min_time']}, random interleaving"
        f" {'on' if settings['interleaving'] else 'off'}).",
        "Times are CPU time per unit.",
        "",
    ]
    for warning in report["warnings"]:
        lines.append(f"Warning: {warning}.")
    if report["warnings"]:
        lines.append("")
    lines += [
        f"## Runtime-disabled observability: {verdict(disabled)}",
        "",
        f"Baseline `{disabled['baseline']}`, candidate"
        f" `{disabled['candidate']}`. Criterion: {disabled['criterion']}.",
        "",
        header, divider, *table_rows(disabled), "",
        f"## Enabled tracing: {verdict(enabled)}",
        "",
        f"Baseline `{enabled['baseline']}`, candidate"
        f" `{enabled['candidate']}`. Criterion: {enabled['criterion']}."
        " The largest unit is the reference; smaller units are stress cases",
        "and are reported without a gate.",
        "",
        header, divider, *table_rows(enabled), "",
    ]
    return "\n".join(lines)


def run_benchmark(executable, output, settings):
    command = [
        str(executable),
        "--benchmark_format=json",
        f"--benchmark_repetitions={settings['repetitions']}",
        f"--benchmark_min_time={settings['min_time']}",
    ]
    if settings["interleaving"]:
        command.append("--benchmark_enable_random_interleaving=true")
    completed = subprocess.run(
        command, check=False, capture_output=True, text=True)
    if completed.returncode != 0:
        sys.stderr.write(completed.stderr)
        raise ReportError(f"{executable.name} exited with"
                          f" {completed.returncode}")
    output.write_text(completed.stdout, encoding="utf-8")
    return json.loads(completed.stdout)


def load_document(path):
    try:
        return json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise ReportError(f"cannot read {path}: {error}") from error


def parse_arguments(argv):
    parser = argparse.ArgumentParser(
        description="Report the D-30 observability overhead from the Google "
                    "Benchmark executables.")
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--disabled-json", type=Path)
    parser.add_argument("--enabled-json", type=Path)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--repetitions", type=int,
                        default=DEFAULT_REPETITIONS)
    parser.add_argument("--min-time", default=DEFAULT_MIN_TIME)
    parser.add_argument("--no-interleaving", action="store_true")
    parser.add_argument("--enforce", action="store_true")
    arguments = parser.parse_args(argv)
    from_files = arguments.disabled_json and arguments.enabled_json
    if not arguments.build_dir and not from_files:
        parser.error("give --build-dir, or both --disabled-json and"
                     " --enabled-json")
    if arguments.build_dir and (arguments.disabled_json
                                or arguments.enabled_json):
        parser.error("--build-dir cannot be combined with result files")
    if arguments.repetitions < 2:
        parser.error("--repetitions must be at least 2")
    return arguments


def main(argv):
    arguments = parse_arguments(argv)
    settings = {
        "repetitions": arguments.repetitions,
        "min_time": arguments.min_time,
        "interleaving": not arguments.no_interleaving,
    }
    arguments.output_dir.mkdir(parents=True, exist_ok=True)
    try:
        if arguments.build_dir:
            directory = arguments.build_dir / BENCHMARK_DIRECTORY
            disabled_document = run_benchmark(
                directory / DISABLED_EXECUTABLE,
                arguments.output_dir / "trace_disabled.json", settings)
            enabled_document = run_benchmark(
                directory / ENABLED_EXECUTABLE,
                arguments.output_dir / "trace_enabled.json", settings)
        else:
            disabled_document = load_document(arguments.disabled_json)
            enabled_document = load_document(arguments.enabled_json)
        report = build_report(disabled_document, enabled_document, settings)
    except ReportError as error:
        sys.stderr.write(f"observability_overhead: {error}\n")
        return 2
    (arguments.output_dir / "observability_overhead.json").write_text(
        json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    markdown = render_markdown(report)
    (arguments.output_dir / "observability_overhead.md").write_text(
        markdown + "\n", encoding="utf-8")
    sys.stdout.write(markdown + "\n")
    if arguments.enforce and not (passed(report["disabled"])
                                  and passed(report["enabled"])):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
