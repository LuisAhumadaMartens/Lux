import argparse
import json
import pathlib
import re
import sys
from collections import Counter

ROOT = pathlib.Path(__file__).resolve().parents[2]
DATA = ROOT / "tools/compatibility/matrix.json"
DOC = ROOT / "docs/compatibility.md"
RELEASE = ROOT / "tools/compatibility/release-testing.json"
WEB_RESULTS = ROOT / "tools/compatibility/web-results"
AD_RESULTS = ROOT / "tools/compatibility/ad-results"
APPLE_RESULTS = ROOT / "tools/compatibility/apple-results"
ANDROID_RESULTS = ROOT / "tools/compatibility/android-results"
APPLE_PLATFORM = "iOS, iPadOS, tvOS"
APPLE_COLUMN = "iOS / iPadOS / tvOS"
AD_BROWSERS = {
    "chromium": "Playwright Chromium",
    "chrome": "Google Chrome",
    "msedge": "Microsoft Edge",
    "firefox": "Playwright Firefox",
    "webkit": "Playwright WebKit",
}
AD_PLATFORMS = {"darwin": "macOS", "linux": "Linux", "win32": "Windows"}
AD_PROFILES = {"desktop": "desktop viewport", "iphone": "iPhone emulation", "android": "Android emulation"}
AD_WINDOW = "desktop-window"
AD_WINDOW_PROFILE = "window"
AD_WINDOW_UNAVAILABLE = {"remote", "omid"}
AD_STATUSES = {"passed", "failed", "not-run"}
AD_CANARY = "canary"
AD_ROWS = {
    "Client-side VAST 4 / VMAP": ("skip", "learn-more", "keyboard", "remote", "shortcut", "controls", "breaks", "pod",
                                  "omid"),
    "Styled fullscreen during ads": ("fullscreen", "resize"),
}
AD_TOUCH_PROFILES = {"iphone", "android"}
AD_KEYBOARD_SCENARIOS = {"keyboard", "remote", "shortcut"}
AD_SCENARIOS = {AD_CANARY, *(scenario for scenarios in AD_ROWS.values() for scenario in scenarios)}
RELEASE_BROWSERS = {
    ("chrome-previous", "linux"): "Previous Google Chrome on Linux",
    ("firefox-previous", "linux"): "Previous Firefox on Linux",
    ("firefox-esr", "linux"): "Firefox ESR on Linux",
}
WEB_BROWSERS = {
    **RELEASE_BROWSERS,
    ("chromium", "darwin"): "Playwright Chromium on macOS",
    ("chrome", "darwin"): "Google Chrome on macOS",
    ("msedge", "darwin"): "Microsoft Edge on macOS",
    ("firefox", "darwin"): "Playwright Firefox on macOS",
    ("webkit", "darwin"): "Playwright WebKit on macOS",
    ("safari", "darwin"): "Safari on macOS",
    ("safari-iphone-simulator", "ios-simulator"): "Safari on the iPhone simulator",
    ("safari-ipad-simulator", "ios-simulator"): "Safari on the iPad simulator",
    ("android-chrome", "android"): "Chrome on the Android emulator",
}
WEB_FIXTURES = {
    "/progressive.mp4": ("H.264/AAC progressive MP4", "Progressive MP4 / fMP4"),
    "/mse/hls-ts.m3u8": ("H.264/AAC HLS TS", "HLS (TS, fMP4/CMAF)"),
    "/mse/hls-fmp4.m3u8": ("H.264/AAC HLS fMP4", "HLS (TS, fMP4/CMAF)"),
    "/mse/dash.mpd": ("H.264/AAC DASH", "DASH"),
    "/mse/matroska.mkv": ("H.264/AAC Matroska remuxed to fMP4", "Progressive WebM / MKV"),
}
STAMPED_WEB_FIXTURES = {
    "/progressive/stamped_vp9_opus.webm": ("VP9 and Opus in WebM", {"vp09.00.10.08", "opus"}),
    "/progressive/stamped_av1_opus.webm": ("AV1 and Opus in WebM", {"av01.0.00M.08", "opus"}),
    "/progressive/stamped_vp9_opus.mkv": ("VP9 and Opus in Matroska", {"vp09.00.10.08", "opus"}),
    "/progressive/stamped_h264_aac.mkv": ("H.264 and AAC in Matroska", {"avc1.64000b", "mp4a.40.2"}),
}
WEB_FIXTURE_DETAILS = WEB_FIXTURES | {
    source: (label, "Progressive WebM / MKV") for source, (label, _) in STAMPED_WEB_FIXTURES.items()
}
RELEASE_WEB_FIXTURES = WEB_FIXTURE_DETAILS | {"/stamped.mp4": ("AV1 progressive MP4", "Progressive MP4 / fMP4")}
WEB_OUTPUT_PATHS = {"mse": "MSE", "webcodecs": "WebCodecs"}
WEB_RUNS = "https://github.com/LuisAhumadaMartens/Lux/actions/runs"
WEB_STATUSES = {"passed": "passed", "failed": "failed", "unsupported": "skipped", "not-run": "unavailable"}
TIER_RULES = {
    "1": "Verified in CI on every change, or on a named device on a fixed cadence where CI cannot run it.",
    "2": "Verified on a reference device before each release.",
    "3": "Best effort. It builds or loads, but no promise, and a defect there does not block a release.",
}
SUPPORTED = re.compile(r"[●◐]")


class MatrixError(ValueError):
    pass


def load(path=DATA):
    return json.loads(path.read_text(encoding="utf-8"))


def validate(data):
    if not isinstance(data, dict):
        raise MatrixError("matrix root must be an object")
    if set(data) != {"schema_version", "tiers", "evidence", "platforms", "tables"}:
        raise MatrixError("matrix root has missing or unknown fields")
    if data.get("schema_version") != 1:
        raise MatrixError("schema_version must be 1")
    if not isinstance(data.get("tiers"), dict) or data.get("tiers") != TIER_RULES:
        raise MatrixError("tier definitions must match ADR-0039")
    evidence = data.get("evidence", {})
    if not isinstance(evidence, dict) or not evidence:
        raise MatrixError("evidence catalogue must not be empty")
    for key, item in evidence.items():
        if not isinstance(item, dict) or not item.get("label"):
            raise MatrixError(f"evidence {key} needs a label")
        if not isinstance(item.get("url"), str) or not item["url"].startswith("https://"):
            raise MatrixError(f"evidence {key} needs an https URL")
    platforms = data.get("platforms")
    if not isinstance(platforms, list):
        raise MatrixError("platforms must be an array")
    for platform in platforms:
        if not isinstance(platform, dict):
            raise MatrixError("platform entries must be objects")
        if not isinstance(platform.get("name"), str) or not isinstance(platform.get("floor"), str):
            raise MatrixError("platform name and floor must be strings")
        tier = str(platform.get("tier"))
        if tier not in TIER_RULES and tier != "n/a" and not re.fullmatch(r"set in M[0-9]+", tier):
            raise MatrixError(f"{platform.get('name')}: invalid tier {tier}")
        if tier == "1" and "fixed cadence" not in data["tiers"][tier]:
            raise MatrixError(f"{platform.get('name')}: tier 1 cadence rule missing")
        check_evidence(platform.get("evidence"), evidence, platform.get("name", "platform"))
        for label, extra_tier in platform.get("additional_tiers", {}).items():
            if str(extra_tier) not in TIER_RULES:
                raise MatrixError(f"{platform['name']}: invalid tier for {label}")
    tables = data.get("tables")
    if not isinstance(tables, list):
        raise MatrixError("tables must be an array")
    for table in tables:
        if not isinstance(table, dict):
            raise MatrixError("table entries must be objects")
        columns = table.get("columns", [])
        if len(columns) < 2:
            raise MatrixError(f"{table.get('title')}: needs at least two columns")
        if not isinstance(table.get("title"), str) or not all(isinstance(column, str) for column in columns):
            raise MatrixError("table title and columns must be strings")
        rows = table.get("rows", [])
        if not isinstance(rows, list):
            raise MatrixError(f"{table.get('title')}: rows must be an array")
        for index, row in enumerate(rows):
            if not isinstance(row, list) or not all(isinstance(cell, str) for cell in row):
                raise MatrixError(f"{table.get('title')} row {index + 1}: cells must be strings")
            if len(row) != len(columns):
                raise MatrixError(f"{table['title']} row {index + 1}: cell count differs from columns")
            check_evidence([table.get("evidence")], evidence, f"{table['title']} row {index + 1}")
            for cell in row[1:]:
                if SUPPORTED.search(cell) and not table.get("evidence"):
                    raise MatrixError(f"{table['title']} row {index + 1}: supported cell has no evidence")
    if not platforms or not tables:
        raise MatrixError("platforms and tables must not be empty")


def check_evidence(keys, catalogue, where):
    if not keys or keys == [None]:
        raise MatrixError(f"{where}: evidence is required")
    for key in keys:
        if key not in catalogue:
            raise MatrixError(f"{where}: unknown evidence key {key}")


def markdown_table(headers, rows):
    result = ["| " + " | ".join(headers) + " |", "|" + "|".join("---" for _ in headers) + "|"]
    result.extend("| " + " | ".join(row) + " |" for row in rows)
    return "\n".join(result)


def evidence_links(keys, evidence):
    return ", ".join(f"[{evidence[key]['label']}]({evidence[key]['url']})" for key in keys)


def matches(value, pattern):
    return isinstance(value, str) and re.fullmatch(pattern, value) is not None


def valid_unsupported_codecs(codecs, allowed, status):
    return (isinstance(codecs, list)
            and all(isinstance(codec, str) and codec in allowed for codec in codecs)
            and len(set(codecs)) == len(codecs)
            and bool(codecs) == (status == "unsupported"))


def release_stamped_web_outcome(fixture, path):
    if "unsupportedCodecs" not in fixture:
        return None
    source, status = fixture["source"], fixture["status"]
    codecs = fixture["unsupportedCodecs"]
    allowed = {"av01.0.00M.08"} if source == "/stamped.mp4" else STAMPED_WEB_FIXTURES[source][1]
    if not valid_unsupported_codecs(codecs, allowed, status):
        raise MatrixError(f"{path}: invalid unsupported codecs for {source}")
    return f"unsupported ({', '.join(codecs)})" if codecs else None


def stamped_web_outcome(fixture, path):
    source, status = fixture["source"], fixture["status"]
    output = fixture.get("outputPath")
    codecs = fixture.get("unsupportedCodecs")
    allowed_codecs = STAMPED_WEB_FIXTURES[source][1]
    if (output is not None and (not isinstance(output, str) or output not in WEB_OUTPUT_PATHS)
            or not valid_unsupported_codecs(codecs, allowed_codecs, status)
            or output is not None and status in ("unsupported", "not-run")
            or output is None and status == "passed"):
        raise MatrixError(f"{path}: invalid output path or unsupported codecs for {source}")
    if status == "unsupported":
        return f"unsupported ({', '.join(codecs)})"
    if status == "failed":
        return f"{WEB_OUTPUT_PATHS[output]} failed" if output is not None else "failed before output selection"
    return WEB_OUTPUT_PATHS.get(output)


def load_web_evidence(directory):
    links = {}
    seen = set()
    for path in sorted(directory.glob("*.json")):
        report = load(path)
        if not isinstance(report, dict) or type(report.get("schema")) is not int or report["schema"] != 1:
            raise MatrixError(f"{path}: expected web result schema 1")
        browser = report.get("browser"), report.get("platform")
        if not all(isinstance(part, str) for part in browser) or browser not in WEB_BROWSERS:
            raise MatrixError(f"{path}: unknown browser and platform combination")
        if browser in seen:
            raise MatrixError(f"{path}: duplicate result for {WEB_BROWSERS[browser]}")
        seen.add(browser)
        if (not matches(report.get("commit"), r"[0-9a-f]{40}")
                or not matches(report.get("runId"), r"[1-9][0-9]*")
                or not matches(report.get("runAttempt"), r"[1-9][0-9]*")):
            raise MatrixError(f"{path}: expected a hosted run, attempt and tested commit")
        fixtures = report.get("fixtures")
        if not isinstance(fixtures, list):
            raise MatrixError(f"{path}: expected a fixtures array")
        release_browser = browser in RELEASE_BROWSERS
        details = RELEASE_WEB_FIXTURES if release_browser else WEB_FIXTURE_DETAILS
        required = RELEASE_WEB_FIXTURES if release_browser else WEB_FIXTURES
        statuses = {}
        outcomes = {}
        for fixture in fixtures:
            source = fixture.get("source") if isinstance(fixture, dict) else None
            if not isinstance(source, str) or source not in details or source in statuses:
                raise MatrixError(f"{path}: unknown or duplicate fixture {source!r}")
            status = fixture.get("status")
            if (fixture.get("format") != details[source][0]
                    or not isinstance(status, str) or status not in WEB_STATUSES):
                raise MatrixError(f"{path}: invalid format or status for {source}")
            statuses[source] = status
            if source not in WEB_FIXTURES:
                outcome = release_stamped_web_outcome if release_browser else stamped_web_outcome
                outcomes[source] = outcome(fixture, path)
        missing = required.keys() - statuses.keys()
        if missing:
            raise MatrixError(f"{path}: missing fixtures: {', '.join(sorted(missing))}")
        version = report.get("version")
        has_observation = "passed" in statuses.values() or any(
            outcome is not None and statuses[source] == "unsupported" for source, outcome in outcomes.items())
        if (version is not None or has_observation) and not matches(version, r"[0-9][A-Za-z0-9.+-]*"):
            raise MatrixError(f"{path}: invalid browser version")
        url = f"{WEB_RUNS}/{report['runId']}/attempts/{report['runAttempt']}"
        for source, (label, row) in required.items():
            if statuses[source] == "passed":
                if source not in WEB_FIXTURES:
                    label = f"Stamped {label} via WebCodecs"
                links.setdefault(row, []).append(f"[{label}, {WEB_BROWSERS[browser]} {version}]({url})")
        for source, outcome in outcomes.items():
            if outcome is not None and version is not None:
                label, row = details[source]
                links.setdefault(row, []).append(f"[{label}, {WEB_BROWSERS[browser]} {version}, {outcome}]({url})")
    return {row: sorted(row_links) for row, row_links in links.items()}


def ad_scenarios(profile, scenarios):
    if profile == AD_WINDOW_PROFILE:
        return [scenario for scenario in scenarios if scenario not in AD_WINDOW_UNAVAILABLE]
    return [scenario for scenario in scenarios
            if scenario not in AD_KEYBOARD_SCENARIOS or profile not in AD_TOUCH_PROFILES]


def load_ad_evidence(directory, column="Web"):
    links = {}
    seen = set()
    for path in sorted(directory.glob("*.json")):
        report = load(path)
        if not isinstance(report, dict) or type(report.get("schema")) is not int or report["schema"] != 1:
            raise MatrixError(f"{path}: expected ad result schema 1")
        browser, platform = report.get("browser"), report.get("platform")
        window = browser == AD_WINDOW
        if (not isinstance(browser, str) or (browser not in AD_BROWSERS and not window)
                or platform not in AD_PLATFORMS):
            raise MatrixError(f"{path}: unknown browser and platform combination")
        name = "the Lux desktop window" if window else AD_BROWSERS[browser]
        identity = (browser, platform) if window else browser
        if identity in seen:
            raise MatrixError(f"{path}: duplicate result for {name}")
        seen.add(identity)
        allowed_profiles = {AD_WINDOW_PROFILE} if window else AD_PROFILES.keys()
        if (not matches(report.get("commit"), r"[0-9a-f]{40}")
                or not matches(report.get("runId"), r"[1-9][0-9]*")
                or not matches(report.get("runAttempt"), r"[1-9][0-9]*")):
            raise MatrixError(f"{path}: expected a hosted run, attempt and tested commit")
        results = report.get("results")
        if not isinstance(results, list) or not results:
            raise MatrixError(f"{path}: expected a results array")
        profiles = {}
        for result in results:
            if not isinstance(result, dict):
                raise MatrixError(f"{path}: invalid result")
            profile, scenario, status = result.get("profile"), result.get("scenario"), result.get("status")
            if (not isinstance(profile, str) or profile not in allowed_profiles
                    or not isinstance(scenario, str) or scenario not in AD_SCENARIOS
                    or status not in AD_STATUSES or scenario in profiles.get(profile, {})):
                raise MatrixError(f"{path}: invalid or duplicate result {profile}/{scenario}")
            profiles.setdefault(profile, {})[scenario] = status
        for profile, statuses in profiles.items():
            missing = set(ad_scenarios(profile, AD_SCENARIOS)) - statuses.keys()
            if missing:
                raise MatrixError(f"{path}: {profile} is missing {', '.join(sorted(missing))}")
        version = report.get("version")
        passed = any(result["status"] == "passed" for result in results)
        if window:
            if version is not None:
                raise MatrixError(f"{path}: the desktop window has no browser version")
        elif (version is not None or passed) and not matches(version, r"[0-9][A-Za-z0-9.+-]*"):
            raise MatrixError(f"{path}: invalid browser version")
        url = f"{WEB_RUNS}/{report['runId']}/attempts/{report['runAttempt']}"
        if column != ("Desktop" if window else "Web"):
            continue
        for profile, statuses in profiles.items():
            for row, scenarios in AD_ROWS.items():
                needed = [AD_CANARY, *ad_scenarios(profile, scenarios)]
                if all(statuses[scenario] == "passed" for scenario in needed):
                    label = (f"Lux desktop window on {AD_PLATFORMS[platform]}" if window else
                             f"{AD_BROWSERS[browser]} {version} on {AD_PLATFORMS[platform]}, {AD_PROFILES[profile]}")
                    links.setdefault(row, []).append(f"[{label}]({url})")
    return {row: sorted(row_links) for row, row_links in links.items()}


def apple_codec_links(report, directory):
    import results

    environment = report["environment"]
    device = environment.get("device")
    system = environment.get("os")
    if (environment.get("output_mode") != "simulator"
            or not matches(device, r"(?:iPhone|iPad|Apple TV)[A-Za-z0-9 ()-]*")
            or not matches(system, r"[0-9]+(?:\.[0-9]+)+")):
        raise MatrixError(f"{directory}: expected an Apple simulator port report")
    url = report["cases"][0]["evidence"]
    job_prefix = f"{WEB_RUNS}/{report['run']['id']}/job/"
    if (not matches(url, re.escape(job_prefix) + r"[1-9][0-9]*")
            or any(case["evidence"] != url for case in report["cases"])):
        raise MatrixError(f"{directory}: expected one port test job in the reported Apple run")
    passed = {case["id"] for case in report["cases"] if case["status"] == "passed"}
    for feature, (profile, required) in results.APPLE_CODEC_CASES.items():
        if required <= passed:
            yield feature, f"[{profile}, {device} simulator {system}]({url})"


def load_apple_evidence(directory):
    import results

    try:
        reports = results.load_results(directory, {APPLE_PLATFORM})
    except results.ResultError as error:
        raise MatrixError(str(error)) from error
    links = {}
    features = {*results.PROGRESSIVE_FEATURES.values(), *results.PROTOCOL_FEATURES.values()}
    for report in reports:
        if report["suite"] == "port":
            for feature, link in apple_codec_links(report, directory):
                links.setdefault(feature, set()).add(link)
            continue
        device = report["environment"].get("device")
        system = report["environment"].get("os")
        if (report["suite"] != "stream" or not matches(device, r"(?:iPhone|iPad|Apple TV)[A-Za-z0-9 ()-]*")
                or not matches(system, r"[0-9]+(?:\.[0-9]+)+")):
            raise MatrixError(f"{directory}: expected an Apple simulator stream report")
        counts = Counter()
        for case in report["cases"]:
            feature = case.get("feature")
            if not case["id"].startswith("conformance.apple_playback.") or (
                    feature is not None and feature not in features):
                raise MatrixError(f"{directory}: invalid Apple playback case {case['id']!r}")
            if case["status"] == "passed" and feature is not None:
                counts[feature] += 1
        for feature, count in counts.items():
            label = f"{device} simulator {system}, {count} passed"
            links.setdefault(feature, set()).add(f"[{label}]({report['run']['url']})")
    return {feature: sorted(row_links) for feature, row_links in links.items()}


def load_android_evidence(directory):
    import results

    try:
        reports = results.load_results(directory, {results.ANDROID_PLATFORM})
    except results.ResultError as error:
        raise MatrixError(str(error)) from error
    links = {}
    for report in reports:
        environment = report["environment"]
        emulator = results.ANDROID_EMULATORS.get(environment.get("device"))
        if (report["suite"] != "stream" or emulator is None or environment.get("output_mode") != "emulator"
                or environment.get("os") != f"API {emulator[0]}"):
            raise MatrixError(f"{directory}: expected an Android emulator stream report")
        url = report["cases"][0]["evidence"]
        job_prefix = f"{WEB_RUNS}/{report['run']['id']}/job/"
        if (not matches(url, re.escape(job_prefix) + r"[1-9][0-9]*")
                or any(case["evidence"] != url for case in report["cases"])):
            raise MatrixError(f"{directory}: expected one emulator test job in the reported Android run")
        for case in report["cases"]:
            feature = results.ANDROID_STREAM_CASES.get(case["id"])
            if feature is None or case.get("feature") != feature[0]:
                raise MatrixError(f"{directory}: invalid Android playback case {case['id']!r}")
            if case["status"] == "passed":
                links.setdefault(feature[0], set()).add(f"[{emulator[1]}, {feature[1]}]({url})")
    return {feature: sorted(row_links) for feature, row_links in links.items()}


def render_document(data, web_evidence=None, ad_evidence=None, desktop_ad_evidence=None, apple_evidence=None,
                    android_evidence=None):
    validate(data)
    evidence = data["evidence"]
    lines = [
        "# Compatibility matrix", "",
        "This matrix records Lux's target platforms and planned media compatibility. A support claim is only verified when the linked evidence meets its tier's cadence.", "",
        "## Support floors", "",
        "Tier 1 is verified in CI on every change, or on a named device on a fixed cadence where CI cannot run it. Tier 2 is verified on a reference device before each release. Tier 3 is best effort; defects do not block a release. Floors move only in a minor release.", "",
    ]
    floor_rows = []
    for platform in data["platforms"]:
        tier = str(platform["tier"])
        tier_text = tier
        if platform.get("additional_tiers"):
            extras = "; ".join(f"{name}: {value}" for name, value in platform["additional_tiers"].items())
            tier_text += "; " + extras
        floor_rows.append([platform["name"], platform["floor"], tier_text,
                           evidence_links(platform["evidence"], evidence)])
    lines.extend([markdown_table(["Platform", "Floor", "Tier", "Evidence"], floor_rows), "",
        "Web builds need WASM SIMD. Threads are optional ([ADR-0037](adr/0037-wasm-threading-and-cross-origin-isolation.md)). Toolchain floors are in [ADR-0013](adr/0013-cpp-language-standard.md).", ""])
    for table in data["tables"]:
        lines.extend([f"## {table['title']}", ""])
        out_rows = []
        for row in table["rows"]:
            cells = [row[0]]
            for column, cell in zip(table["columns"][1:], row[1:]):
                if SUPPORTED.search(cell):
                    cell = f"[{cell}]({evidence[table['evidence']]['url']})"
                    if column == "Web":
                        if table["title"] == "Sources and protocols" and web_evidence:
                            cell = "<br>".join([cell, *web_evidence.get(row[0], [])])
                        if table["title"] == "Ads" and ad_evidence:
                            cell = "<br>".join([cell, *ad_evidence.get(row[0], [])])
                    if column == "Desktop" and table["title"] == "Ads" and desktop_ad_evidence:
                        cell = "<br>".join([cell, *desktop_ad_evidence.get(row[0], [])])
                    if apple_evidence and (table["title"], column) in (
                        ("Sources and protocols", APPLE_COLUMN), ("Codecs", "Apple (VideoToolbox/AudioToolbox)"),
                    ):
                        cell = "<br>".join([cell, *apple_evidence.get(row[0], [])])
                    if android_evidence and (table["title"], column) == ("Sources and protocols", "Android / Google TV"):
                        cell = "<br>".join([cell, *android_evidence.get(row[0], [])])
                cells.append(cell)
            out_rows.append(cells)
        lines.extend([markdown_table(table["columns"], out_rows), ""])
        if table["title"] == "Sources and protocols":
            lines.extend(["Android and Google TV reference-device checks for hardware decoding, tunnelling, "
                          "passthrough, refresh-rate switching and A/V synchronisation are unverified.", ""])
        lines.extend(table.get("notes", []))
        if table.get("notes"):
            lines.append("")
    lines.extend(["## Evidence tiers", ""])
    for tier, description in TIER_RULES.items():
        lines.append(f"- **Tier {tier}:** {description}")
    lines.append("")
    return "\n".join(lines)


def render_release(data):
    validate(data)
    result = {"schema_version": 1, "platforms": [], "release_tests": []}
    for platform in data["platforms"]:
        if str(platform["tier"]) in ("1", "2"):
            result["platforms"].append({"name": platform["name"], "floor": platform["floor"],
                                        "tier": platform["tier"],
                                        "evidence": [data["evidence"][key] for key in platform["evidence"]]})
    for table in data["tables"]:
        for row in table["rows"]:
            for column, cell in zip(table["columns"][1:], row[1:]):
                if SUPPORTED.search(cell):
                    result["release_tests"].append({"area": table["title"], "capability": row[0],
                                                    "platform": column, "target": cell,
                                                    "evidence": data["evidence"][table["evidence"]]})
    return json.dumps(result, ensure_ascii=False, indent=2) + "\n"


def render():
    data = load()
    document = render_document(data, load_web_evidence(WEB_RESULTS), load_ad_evidence(AD_RESULTS),
                               load_ad_evidence(AD_RESULTS, "Desktop"), load_apple_evidence(APPLE_RESULTS),
                               load_android_evidence(ANDROID_RESULTS))
    return {DOC: document, RELEASE: render_release(data)}


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args(argv)
    try:
        for path, content in render().items():
            if args.check:
                if not path.is_file() or path.read_text(encoding="utf-8") != content:
                    raise MatrixError(f"stale generated file: {path.relative_to(ROOT)}")
            else:
                path.write_text(content, encoding="utf-8")
    except (OSError, json.JSONDecodeError, MatrixError) as error:
        print(f"compatibility matrix: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
