import argparse
import html
import importlib
import json
import pathlib
import sys
import xml.etree.ElementTree as ElementTree

import generate
import results as results_module

HISTORY_LIMIT = 50
GATED_TIERS = ("1", "2")
SEVERITY = {"failed": 3, "unavailable": 2, "skipped": 1, "passed": 0}
LABELS = {"passed": "pass", "failed": "FAIL", "skipped": "skip", "unavailable": "n/a"}
SOURCES_TABLE = "Sources and protocols"
COLUMN_PLATFORMS = {
    "Desktop": ("macOS", "Linux", "Windows"),
    "Web": ("Web, desktop", "Web, iPhone and iPad", "Web, Android", "Web, TV"),
    "Android / Google TV": ("Android / Google TV",),
    "iOS / iPadOS / tvOS": ("iOS, iPadOS, tvOS",),
}
STYLE = (
    "body{font-family:system-ui,sans-serif;margin:2rem;color:#1b1b1b;background:#fff}"
    "table{border-collapse:collapse;margin:1rem 0}"
    "th,td{border:1px solid #888;padding:.25rem .6rem;text-align:left;vertical-align:top}"
    "td.passed{background:#d8f0d8}td.failed{background:#f6c9c9;font-weight:bold}"
    "td.skipped,td.unavailable{background:#f3ecc4}"
    "a{color:#0b4f9e}"
)


def worst(statuses):
    return max(statuses, key=lambda status: SEVERITY[status])


def column_label(result):
    environment = result["environment"]
    detail = environment.get("toolchain") or " ".join(
        part for part in (environment.get("browser"), environment.get("browser_version")) if part)
    return f"{result['platform']} ({detail})" if detail else result["platform"]


def latest_commit(results):
    return max(results, key=lambda result: (result["created"], result["commit"]))["commit"]


def summarise(result_list):
    counts = {status: 0 for status in results_module.STATUSES}
    for result in result_list:
        for case in result["cases"]:
            counts[case["status"]] += 1
    return counts


def build_model(results, matrix):
    if not results:
        raise results_module.ResultError("no results to show")
    platforms = [platform["name"] for platform in matrix["platforms"]]
    commits = {}
    for result in results:
        commits.setdefault(result["commit"], []).append(result)
    ordered = sorted(commits, key=lambda commit: (max(r["created"] for r in commits[commit]), commit), reverse=True)
    history = []
    for commit in ordered[:HISTORY_LIMIT]:
        row = {"commit": commit, "created": max(r["created"] for r in commits[commit]), "platforms": {}}
        for platform in platforms:
            selected = [r for r in commits[commit] if r["platform"] == platform]
            if selected:
                row["platforms"][platform] = summarise(selected)
        history.append(row)
    latest = ordered[0]
    columns = sorted({column_label(r) for r in commits[latest]}, key=lambda label: (
        platforms.index(label.split(" (")[0]), label))
    grid = {}
    for result in commits[latest]:
        for case in result["cases"]:
            key = (result["suite"], case["id"])
            cell = {"status": case["status"], "evidence": case["evidence"]}
            if case.get("reason"):
                cell["reason"] = case["reason"]
            existing = grid.setdefault(key, {}).get(column_label(result))
            if existing is None or SEVERITY[case["status"]] > SEVERITY[existing["status"]]:
                grid[key][column_label(result)] = cell
    cells = [{"suite": suite, "case": case, "results": grid[(suite, case)]} for suite, case in sorted(grid)]
    totals = {}
    for platform in platforms:
        for suite in results_module.SUITES:
            selected = [r for r in commits[latest] if r["platform"] == platform and r["suite"] == suite]
            if selected:
                counts = summarise(selected)
                totals.setdefault(platform, {})[suite] = {
                    "status": worst([case["status"] for r in selected for case in r["cases"]]),
                    "counts": counts,
                }
    return {"latest": latest, "columns": columns, "cases": cells, "totals": totals, "history": history,
            "platforms": platforms, "features": feature_statuses(commits[latest])}


def feature_statuses(selected):
    features = {}
    for result in selected:
        for case in result["cases"]:
            if "feature" not in case:
                continue
            cell = features.setdefault(case["feature"], {})
            current = cell.get(result["platform"])
            if current is None or SEVERITY[case["status"]] > SEVERITY[current]:
                cell[result["platform"]] = case["status"]
    return features


def sources_table(matrix):
    for table in matrix["tables"]:
        if table["title"] == SOURCES_TABLE:
            return table
    raise results_module.ResultError(f"the matrix has no {SOURCES_TABLE!r} table")


def drift(results, matrix, commit=None):
    if not results:
        return ["no results to compare with the matrix"], []
    commit = commit or latest_commit(results)
    selected = [result for result in results if result["commit"] == commit]
    if not selected:
        return [f"no results for commit {commit}"], []
    table = sources_table(matrix)
    rows = {row[0]: row for row in table["rows"]}
    columns = table["columns"]
    if set(columns[1:]) != set(COLUMN_PLATFORMS):
        return [f"the {SOURCES_TABLE!r} columns do not match the platform map"], []
    tiers = {platform["name"]: str(platform["tier"]) for platform in matrix["platforms"]}
    measured = feature_statuses(selected)
    errors = []
    unknown = sorted(set(measured) - set(rows))
    errors.extend(f"results name the unknown feature {feature!r}" for feature in unknown)
    notes = []
    for feature, row in rows.items():
        for index, column in enumerate(columns[1:], start=1):
            claimed = bool(generate.SUPPORTED.search(row[index]))
            statuses = {platform: measured.get(feature, {}).get(platform)
                        for platform in COLUMN_PLATFORMS[column]}
            reported = {platform: status for platform, status in statuses.items() if status is not None}
            if not reported:
                if claimed:
                    notes.append(f"{feature} / {column}: claimed but not measured at {commit[:12]}")
                continue
            if claimed:
                for platform, status in sorted(reported.items()):
                    if status == "failed" and tiers[platform] in GATED_TIERS:
                        errors.append(f"{feature} / {column}: the matrix claims support but {platform} failed")
            elif all(status == "passed" for status in reported.values()):
                errors.append(f"{feature} / {column}: every measured case passed but the matrix claims no support")
    return errors, notes


def link(url, text):
    return f'<a href="{html.escape(url, quote=True)}">{html.escape(text)}</a>'


def render_html(model):
    latest = model["latest"]
    parts = ["<!doctype html>", '<html lang="en-GB">', "<head>", '<meta charset="utf-8">',
             "<title>Lux conformance dashboard</title>", f"<style>{STYLE}</style>", "</head>", "<body>",
             "<h1>Lux conformance dashboard</h1>",
             f"<p>Latest commit {html.escape(latest[:12])}. A cell is green only when every case in it passed.</p>",
             "<h2>Platforms by suite</h2>", "<table>",
             "<tr><th>Platform</th>" + "".join(f"<th>{suite}</th>" for suite in results_module.SUITES) + "</tr>"]
    for platform in model["platforms"]:
        if platform not in model["totals"]:
            continue
        row = [f"<td>{html.escape(platform)}</td>"]
        for suite in results_module.SUITES:
            entry = model["totals"][platform].get(suite)
            if entry is None:
                row.append("<td></td>")
                continue
            counts = entry["counts"]
            text = (f"{LABELS[entry['status']]}: {counts['passed']} passed, {counts['failed']} failed, "
                    f"{counts['skipped'] + counts['unavailable']} not run")
            row.append(f'<td class="{entry["status"]}">{html.escape(text)}</td>')
        parts.append("<tr>" + "".join(row) + "</tr>")
    parts.append("</table>")
    if model["features"]:
        shown = [p for p in model["platforms"] if any(p in cell for cell in model["features"].values())]
        parts.extend(["<h2>Sources by platform</h2>", "<table>",
                      "<tr><th>Source</th>" + "".join(f"<th>{html.escape(p)}</th>" for p in shown) + "</tr>"])
        for feature in sorted(model["features"]):
            row = [f"<td>{html.escape(feature)}</td>"]
            for platform in shown:
                status = model["features"][feature].get(platform)
                row.append("<td></td>" if status is None else f'<td class="{status}">{LABELS[status]}</td>')
            parts.append("<tr>" + "".join(row) + "</tr>")
        parts.append("</table>")
    parts.append("<h2>Cases at the latest commit</h2>")
    for suite in results_module.SUITES:
        rows = [case for case in model["cases"] if case["suite"] == suite]
        if not rows:
            continue
        parts.extend([f"<h3>{suite}</h3>", "<table>",
                      "<tr><th>Case</th>" + "".join(f"<th>{html.escape(c)}</th>" for c in model["columns"]) + "</tr>"])
        for case in rows:
            row = [f"<td>{html.escape(case['case'])}</td>"]
            for column in model["columns"]:
                cell = case["results"].get(column)
                if cell is None:
                    row.append("<td></td>")
                    continue
                text = link(cell["evidence"], LABELS[cell["status"]])
                if cell.get("reason"):
                    text += " " + html.escape(cell["reason"])
                row.append(f'<td class="{cell["status"]}">{text}</td>')
            parts.append("<tr>" + "".join(row) + "</tr>")
        parts.append("</table>")
    parts.extend(["<h2>History</h2>", "<table>",
                  "<tr><th>Commit</th><th>Created</th>" +
                  "".join(f"<th>{html.escape(p)}</th>" for p in model["platforms"] if p in model["totals"]) + "</tr>"])
    shown = [p for p in model["platforms"] if p in model["totals"]]
    for row in model["history"]:
        cells = []
        for platform in shown:
            counts = row["platforms"].get(platform)
            if counts is None:
                cells.append("<td></td>")
                continue
            status = "failed" if counts["failed"] else "passed" if counts["passed"] and not (
                counts["skipped"] + counts["unavailable"]) else "skipped"
            cells.append(f'<td class="{status}">{counts["passed"]}/{counts["failed"]}/'
                         f'{counts["skipped"] + counts["unavailable"]}</td>')
        parts.append(f"<tr><td>{html.escape(row['commit'][:12])}</td><td>{html.escape(row['created'])}</td>"
                     + "".join(cells) + "</tr>")
    parts.extend(["</table>", "<p>History cells list passed, failed and not-run cases.</p>", "</body>", "</html>", ""])
    return "\n".join(parts)


def gate(results, matrix, commit=None, require=()):
    if not results:
        return ["no results to gate on"]
    commit = commit or latest_commit(results)
    tiers = {platform["name"]: str(platform["tier"]) for platform in matrix["platforms"]}
    selected = [result for result in results if result["commit"] == commit]
    errors = []
    if not selected:
        errors.append(f"no results for commit {commit}")
    for result in selected:
        if tiers[result["platform"]] not in GATED_TIERS:
            continue
        for case in result["cases"]:
            if case["status"] == "failed":
                errors.append(f"{result['platform']} {result['suite']}: {case['id']} failed")
    present = {result["platform"] for result in selected}
    for platform in require:
        if platform not in tiers:
            errors.append(f"unknown required platform {platform!r}")
        elif platform not in present:
            errors.append(f"{platform}: no results for commit {commit}")
    return errors


def parse_environment(items):
    environment = {}
    for item in items:
        key, separator, value = item.partition("=")
        if not separator or key not in results_module.ENVIRONMENT_KEYS or not value:
            raise results_module.ResultError(f"invalid environment entry {item!r}")
        environment[key] = value
    return environment


def write_json(path, value):
    path = pathlib.Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def load_manifest(path):
    tools = str(generate.ROOT / "tools/conformance")
    if tools not in sys.path:
        sys.path.insert(0, tools)
    return importlib.import_module("manifest").load(path)


def command_collect(args, matrix):
    versions = {}
    if args.interface_header:
        versions["interface"] = results_module.interface_version(args.interface_header)
    features = {}
    if args.manifest:
        versions["manifest_sha256"] = results_module.manifest_digest(args.manifest)
        features = results_module.manifest_features(load_manifest(args.manifest)["entries"])
    run = results_module.run_record(args.run_id, args.run_attempt)
    collected = results_module.from_junit(
        args.junit, commit=args.commit, created=args.created, run=run, platform=args.platform,
        environment=parse_environment(args.env), versions=versions, features=features, job_id=args.job_id)
    platforms = results_module.platform_names(matrix)
    for result in collected:
        results_module.validate(result, platforms)
    if not collected:
        raise results_module.ResultError(f"{args.junit}: no conformance cases")
    write_json(args.output, collected)


def command_convert_web(args, matrix):
    report = json.loads(pathlib.Path(args.report).read_text(encoding="utf-8"))
    result = results_module.from_web_report(report, args.created)
    results_module.validate(result, results_module.platform_names(matrix))
    write_json(args.output, [result])


def command_convert_android(args, matrix):
    report = json.loads(pathlib.Path(args.report).read_text(encoding="utf-8"))
    run = results_module.run_record(args.run_id, args.run_attempt)
    result = results_module.from_android_report(report, commit=args.commit, created=args.created, run=run,
                                                job_id=args.job_id, emulator=args.emulator)
    results_module.validate(result, results_module.platform_names(matrix))
    write_json(args.output, [result])


def archive(previous, current, keep):
    merged = {results_module.result_identity(result): result for result in previous}
    merged.update({results_module.result_identity(result): result for result in current})
    commits = {}
    for result in merged.values():
        commits.setdefault(result["commit"], []).append(result)
    ordered = sorted(commits, key=lambda commit: (max(r["created"] for r in commits[commit]), commit), reverse=True)
    return {commit: sorted(commits[commit], key=results_module.result_identity) for commit in ordered[:keep]}


def command_archive(args, matrix):
    platforms = results_module.platform_names(matrix)
    current = results_module.load_results(args.results, platforms)
    if not current:
        raise results_module.ResultError(f"{args.results}: no results to archive")
    previous_root = pathlib.Path(args.previous) if args.previous else None
    previous = []
    if previous_root and previous_root.is_dir():
        previous = results_module.load_results(previous_root, platforms)
    output = pathlib.Path(args.output)
    output.mkdir(parents=True, exist_ok=True)
    for stale in output.glob("*.json"):
        stale.unlink()
    for commit, batch in archive(previous, current, args.keep).items():
        write_json(output / f"{commit}.json", batch)


def command_build(args, matrix):
    loaded = results_module.load_results(args.results, results_module.platform_names(matrix))
    model = build_model(loaded, matrix)
    output = pathlib.Path(args.output)
    output.mkdir(parents=True, exist_ok=True)
    (output / "index.html").write_text(render_html(model), encoding="utf-8")
    write_json(output / "dashboard.json", model)


def command_gate(args, matrix):
    loaded = results_module.load_results(args.results, results_module.platform_names(matrix))
    errors = gate(loaded, matrix, args.commit, args.require)
    for error in errors:
        print(error, file=sys.stderr)
    return 1 if errors else 0


def command_drift(args, matrix):
    loaded = results_module.load_results(args.results, results_module.platform_names(matrix))
    errors, notes = drift(loaded, matrix, args.commit)
    for note in notes:
        print(note)
    for error in errors:
        print(error, file=sys.stderr)
    return 1 if errors else 0


def parser():
    root = argparse.ArgumentParser()
    commands = root.add_subparsers(dest="command", required=True)
    collect = commands.add_parser("collect")
    collect.add_argument("--junit", required=True)
    collect.add_argument("--commit", required=True)
    collect.add_argument("--created", required=True)
    collect.add_argument("--run-id", required=True)
    collect.add_argument("--run-attempt", required=True)
    collect.add_argument("--job-id")
    collect.add_argument("--platform", required=True)
    collect.add_argument("--env", action="append", default=[])
    collect.add_argument("--interface-header")
    collect.add_argument("--manifest")
    collect.add_argument("--output", required=True)
    convert = commands.add_parser("convert-web")
    convert.add_argument("--report", required=True)
    convert.add_argument("--created", required=True)
    convert.add_argument("--output", required=True)
    android = commands.add_parser("convert-android")
    android.add_argument("--report", required=True)
    android.add_argument("--commit", required=True)
    android.add_argument("--created", required=True)
    android.add_argument("--run-id", required=True)
    android.add_argument("--run-attempt", required=True)
    android.add_argument("--job-id", required=True)
    android.add_argument("--emulator", required=True, choices=results_module.ANDROID_EMULATORS)
    android.add_argument("--output", required=True)
    build = commands.add_parser("build")
    build.add_argument("--results", required=True)
    build.add_argument("--output", required=True)
    store = commands.add_parser("archive")
    store.add_argument("--results", required=True)
    store.add_argument("--previous")
    store.add_argument("--output", required=True)
    store.add_argument("--keep", type=int, default=HISTORY_LIMIT)
    check = commands.add_parser("gate")
    check.add_argument("--results", required=True)
    check.add_argument("--commit")
    check.add_argument("--require", action="append", default=[])
    compare = commands.add_parser("drift")
    compare.add_argument("--results", required=True)
    compare.add_argument("--commit")
    return root


def main(argv=None):
    args = parser().parse_args(argv)
    try:
        matrix = generate.load()
        handler = {"collect": command_collect, "convert-web": command_convert_web,
                   "convert-android": command_convert_android,
                   "archive": command_archive, "build": command_build, "gate": command_gate,
                   "drift": command_drift}[args.command]
        return handler(args, matrix) or 0
    except (OSError, ValueError, KeyError, ElementTree.ParseError) as error:
        print(f"conformance results: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
