import argparse
import json
import pathlib
import sys

STATUSES = ("passed", "unsupported", "failed", "not-run")


class ParityError(ValueError):
    pass


def load(directory):
    reports = []
    for path in sorted(pathlib.Path(directory).glob("*.json")):
        try:
            report = json.loads(path.read_text(encoding="utf-8"))
        except json.JSONDecodeError as error:
            raise ParityError(f"{path.name}: {error}") from error
        if not isinstance(report, dict) or report.get("schema") != 1:
            raise ParityError(f"{path.name}: schema 1 expected")
        modes = report.get("modes")
        if not isinstance(modes, list) or not modes:
            raise ParityError(f"{path.name}: no modes")
        for mode in modes:
            if not isinstance(mode, dict):
                raise ParityError(f"{path.name}: a mode must be an object")
            fixtures = mode.get("fixtures")
            if (not isinstance(mode.get("name"), str) or not isinstance(mode.get("threaded"), bool)
                    or not isinstance(fixtures, list)):
                raise ParityError(f"{path.name}: a mode needs a name, threaded and fixtures")
            for fixture in fixtures:
                if (not isinstance(fixture, dict) or not isinstance(fixture.get("source"), str)
                        or fixture.get("status") not in STATUSES):
                    raise ParityError(f"{path.name}: {mode['name']} has an invalid fixture")
        reports.append(report)
    if not reports:
        raise ParityError("no parity reports")
    return reports


def browser_label(report):
    version = report.get("version")
    return f"{report.get('browser')} {version}" if version else str(report.get("browser"))


def mode_label(mode):
    page = "Cross-origin isolated" if mode.get("isolated") else "Unisolated"
    return f"{page}, `{mode.get('threading')}`"


def counts(fixtures):
    total = {status: 0 for status in STATUSES}
    for fixture in fixtures:
        total[fixture["status"]] += 1
    return total


def divergences(report):
    by_source = {}
    for mode in report["modes"]:
        build = "threaded" if mode["threaded"] else "single-threaded"
        for fixture in mode["fixtures"]:
            by_source.setdefault(fixture["source"], {}).setdefault(build, set()).add(fixture["status"])
    found = []
    for source, builds in by_source.items():
        statuses = set().union(*builds.values())
        if len(builds) > 1 and len(statuses) > 1:
            found.append((source, {build: sorted(values) for build, values in sorted(builds.items())}))
    return found


def summary(reports, title):
    lines = [f"### {title}", "",
             "| Browser | Page and `engine.threading` | Build | Passed | Unsupported | Failed | Not run |",
             "| --- | --- | --- | --- | --- | --- | --- |"]
    builds = {}
    for report in reports:
        for mode in report["modes"]:
            build = "threaded" if mode["threaded"] else "single-threaded"
            total = counts(mode["fixtures"])
            entry = builds.setdefault(build, {status: 0 for status in STATUSES})
            for status in STATUSES:
                entry[status] += total[status]
            lines.append(f"| {browser_label(report)} | {mode_label(mode)} | {build} | {total['passed']} | "
                         f"{total['unsupported']} | {total['failed']} | {total['not-run']} |")
    lines.append("")
    for build in ("single-threaded", "threaded"):
        if build in builds:
            entry = builds[build]
            ran = sum(entry.values())
            lines.append(f"- {build.capitalize()} build: {entry['passed']} of {ran} fixture runs passed.")
    found = [(browser_label(report), source, outcome)
             for report in reports for source, outcome in divergences(report)]
    lines.append("")
    if found:
        lines.append("Fixtures whose outcome differs between the builds:")
        lines.append("")
        for browser, source, outcome in found:
            detail = "; ".join(f"{build} {', '.join(values)}" for build, values in outcome.items())
            lines.append(f"- {browser}, `{source}`: {detail}")
    else:
        lines.append("Every fixture has the same outcome on both builds.")
    lines.append("")
    return "\n".join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description="Summarise Wasm build parity reports by build.")
    parser.add_argument("--results", required=True, type=pathlib.Path)
    parser.add_argument("--title", default="Wasm build parity")
    args = parser.parse_args(argv)
    try:
        reports = load(args.results)
    except ParityError as error:
        print(error, file=sys.stderr)
        return 1
    sys.stdout.write(summary(reports, args.title))
    return 0


if __name__ == "__main__":
    sys.exit(main())
