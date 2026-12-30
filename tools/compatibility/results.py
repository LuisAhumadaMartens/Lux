import hashlib
import json
import pathlib
import re
import xml.etree.ElementTree as ElementTree

import generate

SCHEMA = 1
SUITES = ("api", "port", "stream")
STATUSES = ("passed", "failed", "skipped", "unavailable")
ENVIRONMENT_KEYS = ("os", "toolchain", "decoder", "output_mode", "browser", "browser_version", "device")
SUITE_PREFIXES = (
    ("conformance.", "stream"),
    ("penumbra_conformance.", "port"),
    ("penumbra_desktop_conformance", "port"),
    ("umbra_api_conformance_tests.", "api"),
    ("api_conformance", "api"),
)
WEB_PLATFORMS = {"darwin": "Web, desktop", "linux": "Web, desktop", "android": "Web, Android", "ios-simulator": "Web, iPhone and iPad"}
PLAYBACK_RUNNERS = ("desktop_playback", "dash_playback")
PROGRESSIVE_FEATURES = {
    "mp4": "Progressive MP4 / fMP4",
    "mov": "Progressive MP4 / fMP4",
    "mpegts": "Progressive MPEG-TS",
    "webm": "Progressive WebM / MKV",
    "matroska": "Progressive WebM / MKV",
}
PROTOCOL_FEATURES = {"hls": "HLS (TS, fMP4/CMAF)", "dash": "DASH"}
ANDROID_PLATFORM = "Android / Google TV"
ANDROID_EMULATORS = {
    "phone-api28": (28, "Phone emulator, API 28"),
    "phone-api36": (36, "Phone emulator, API 36"),
    "phone-16kb-api36": (36, "16 KiB phone emulator, API 36"),
    "android-tv-api36": (36, "Android TV emulator, API 36"),
    "google-tv-api36": (36, "Google TV emulator, API 36"),
    "atd-api36": (36, "Automated Test Device emulator, API 36"),
}
ANDROID_STREAM_CASES = {
    "cat.lux.core.LuxPlayerPlaybackTest.seekWhilePlayingReachesTheTargetAndThenTheEnd":
        ("Progressive MP4 / fMP4", "H.264 MP4 seek and end of stream"),
    "cat.lux.core.LuxPlayerPlaybackTest.playsAMuxedHlsMediaPlaylistIntoASurfaceToTheEnd":
        ("HLS (TS, fMP4/CMAF)", "HLS fMP4 playback"),
}
APPLE_VIDEO_PLAYBACK = ("penumbra_apple_player_test.Codecs/SampleBufferPlayerSystemTest."
                        "PlaysTheClipToTheEndThroughTheRenderers/")
APPLE_VIDEO_DECODE = ("penumbra_apple_core_media_test.Clips/VideoToolboxDecodeTest."
                      "DecodesEverySampleOfTheClip/")
APPLE_MP3_DECODE = ("penumbra_apple_core_media_test.Versions/CoreMediaMp3Test."
                    "SamplesDecodeThroughTheFormatDescription/")
APPLE_CODEC_CASES = {
    "H.264 / AVC": ("H.264 High", {
        APPLE_VIDEO_PLAYBACK + '"h264_high_bframes.mp4"', APPLE_VIDEO_DECODE + '"h264_high_bframes.mp4"',
    }),
    "H.265 / HEVC": ("HEVC Main and Main 10", {
        APPLE_VIDEO_PLAYBACK + '"hevc_main_bframes.mp4"', APPLE_VIDEO_PLAYBACK + '"hevc_main10_bframes.mp4"',
        APPLE_VIDEO_DECODE + '"hevc_main_bframes.mp4"',
    }),
    "AAC": ("AAC-LC", {"penumbra_apple_core_media_test.CoreMediaAudioTest.AacSamplesDecodeThroughTheFormatDescription"}),
    "AC-3 / E-AC-3": ("AC-3 and E-AC-3 stereo", {
        "penumbra_apple_core_media_test.CoreMediaAudioTest.Ac3SamplesDecodeThroughTheFormatDescription",
        "penumbra_apple_core_media_test.CoreMediaAudioTest.Eac3SamplesDecodeThroughTheFormatDescription",
    }),
    "FLAC, MP3": ("MP3 (MPEG-1, 2, and 2.5)", {
        APPLE_MP3_DECODE + "Mpeg1InQuickTime", APPLE_MP3_DECODE + "Mpeg2InMp4", APPLE_MP3_DECODE + "Mpeg25InQuickTime",
    }),
}
RUN_URL = generate.WEB_RUNS
COMMIT = re.compile(r"[0-9a-f]{40}")
TIMESTAMP = re.compile(r"[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z")
POSITIVE = re.compile(r"[1-9][0-9]*")
INTERFACE_VERSION = re.compile(r"inline constexpr int kApiVersion = ([0-9]+);")
TOP_LEVEL = {"schema", "suite", "commit", "created", "run", "versions", "environment", "platform", "cases"}


class ResultError(ValueError):
    pass


def suite_for(name):
    if any(name in cases for _, cases in APPLE_CODEC_CASES.values()):
        return "port"
    for prefix, suite in SUITE_PREFIXES:
        if name.startswith(prefix):
            return suite
    return None


def run_record(run_id, run_attempt):
    if not POSITIVE.fullmatch(run_id) or not POSITIVE.fullmatch(run_attempt):
        raise ResultError("run id and attempt must be positive integers")
    return {"id": run_id, "attempt": run_attempt, "url": f"{RUN_URL}/{run_id}/attempts/{run_attempt}"}


def interface_version(header):
    found = INTERFACE_VERSION.search(pathlib.Path(header).read_text(encoding="utf-8"))
    if not found:
        raise ResultError(f"{header}: no kApiVersion")
    return int(found.group(1))


def manifest_digest(path):
    return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()


def junit_status(case):
    if case.find("failure") is not None or case.find("error") is not None or case.get("status") == "fail":
        return "failed"
    if case.find("skipped") is not None or case.get("status") in ("notrun", "disabled"):
        return "skipped"
    return "passed"


def failure_reason(case):
    for tag in ("failure", "error", "skipped"):
        element = case.find(tag)
        if element is not None:
            return (element.get("message") or "").strip()[:200] or None
    return None


def manifest_features(entries):
    features = {}
    for entry in entries:
        protocol = entry.get("protocol")
        if protocol == "progressive":
            feature = PROGRESSIVE_FEATURES.get(entry.get("container"))
        else:
            feature = PROTOCOL_FEATURES.get(protocol)
        if feature is not None:
            features[entry["id"]] = feature
    return features


def case_feature(name, features):
    parts = name.split(".")
    if len(parts) < 3 or parts[0] != "conformance" or parts[1] not in PLAYBACK_RUNNERS:
        return None
    return features.get(parts[2])


def from_junit(path, *, commit, created, run, platform, environment, versions, features=None, job_id=None):
    evidence = run["url"]
    if job_id is not None:
        if not POSITIVE.fullmatch(job_id):
            raise ResultError("job id must be a positive integer")
        evidence = f"{RUN_URL}/{run['id']}/job/{job_id}"
    root = ElementTree.parse(path).getroot()
    by_suite = {}
    for case in root.iter("testcase"):
        name = case.get("name", "")
        suite = suite_for(name)
        if suite is None:
            continue
        entry = {"id": name, "status": junit_status(case), "evidence": evidence}
        feature = case_feature(name, features or {})
        if feature is not None:
            entry["feature"] = feature
        reason = failure_reason(case)
        if reason:
            entry["reason"] = reason
        by_suite.setdefault(suite, []).append(entry)
    results = []
    for suite in sorted(by_suite):
        cases = sorted(by_suite[suite], key=lambda entry: entry["id"])
        results.append({"schema": SCHEMA, "suite": suite, "commit": commit, "created": created,
                        "run": run, "versions": versions, "platform": platform,
                        "environment": environment, "cases": cases})
    return results


def from_android_report(report, *, commit, created, run, job_id, emulator):
    if emulator not in ANDROID_EMULATORS or not POSITIVE.fullmatch(job_id):
        raise ResultError("expected a known Android emulator and a positive job id")
    if (not isinstance(report, dict) or type(report.get("schema")) is not int or report["schema"] != 1
            or report.get("outcome") != "passed" or not isinstance(report.get("cases"), list)):
        raise ResultError("expected a successful Android core instrumentation report with schema 1")
    cases = []
    seen = set()
    for case in report["cases"]:
        if (not isinstance(case, dict) or not isinstance(case.get("name"), str) or not case["name"]
                or case.get("outcome") not in ("passed", "skipped") or case["name"] in seen):
            raise ResultError("invalid or duplicate Android instrumentation case")
        name = case["name"]
        seen.add(name)
        if name in ANDROID_STREAM_CASES:
            cases.append({"id": name, "status": case["outcome"], "feature": ANDROID_STREAM_CASES[name][0],
                          "evidence": f"{RUN_URL}/{run['id']}/job/{job_id}"})
    if not cases:
        raise ResultError("no recognised Android stream cases in the instrumentation report")
    api, _ = ANDROID_EMULATORS[emulator]
    return {"schema": SCHEMA, "suite": "stream", "commit": commit, "created": created, "run": run,
            "versions": {}, "platform": ANDROID_PLATFORM,
            "environment": {"device": emulator, "os": f"API {api}", "output_mode": "emulator"},
            "cases": sorted(cases, key=lambda case: case["id"])}


def from_web_report(report, created):
    key = (report.get("browser"), report.get("platform"))
    if key not in generate.WEB_BROWSERS:
        raise ResultError(f"unknown browser and platform {key}")
    run = run_record(str(report.get("runId")), str(report.get("runAttempt")))
    environment = {"os": str(report["platform"]), "browser": str(report["browser"]), "output_mode": "mse"}
    release_browser = key in generate.RELEASE_BROWSERS
    details = generate.RELEASE_WEB_FIXTURES if release_browser else generate.WEB_FIXTURE_DETAILS
    if report.get("version"):
        environment["browser_version"] = str(report["version"])
    cases = []
    for fixture in report.get("fixtures", []):
        source = fixture.get("source")
        status = generate.WEB_STATUSES.get(fixture.get("status"))
        if source not in details or status is None:
            raise ResultError(f"unknown fixture or status for {source!r}")
        mode = "mse"
        reason = None
        if source not in generate.WEB_FIXTURES:
            environment.pop("output_mode", None)
            if release_browser:
                mode = "webcodecs"
                reason = generate.release_stamped_web_outcome(fixture, run["url"])
            else:
                mode = "auto"
                reason = generate.stamped_web_outcome(fixture, run["url"])
        case = {"id": f"web.{mode}{source.replace('/', '.')}",
                "status": status, "evidence": run["url"], "feature": details[source][1]}
        if reason is not None:
            case["reason"] = reason
        cases.append(case)
    cases.sort(key=lambda entry: entry["id"])
    return {"schema": SCHEMA, "suite": "stream", "commit": report.get("commit"), "created": created,
            "run": run, "versions": {}, "platform": WEB_PLATFORMS[report["platform"]],
            "environment": environment, "cases": cases}


def validate(result, platforms):
    if not isinstance(result, dict) or set(result) - TOP_LEVEL:
        raise ResultError("result must be an object with known fields only")
    for field in ("schema", "suite", "commit", "created", "run", "versions", "environment", "platform", "cases"):
        if field not in result:
            raise ResultError(f"missing field {field}")
    if result["schema"] != SCHEMA or type(result["schema"]) is not int:
        raise ResultError("result schema must be 1")
    if result["suite"] not in SUITES:
        raise ResultError(f"unknown suite {result['suite']!r}")
    if not isinstance(result["commit"], str) or not COMMIT.fullmatch(result["commit"]):
        raise ResultError("commit must be a 40-digit lower-case hexadecimal revision")
    if not isinstance(result["created"], str) or not TIMESTAMP.fullmatch(result["created"]):
        raise ResultError("created must be a UTC timestamp such as 2026-12-13T20:00:00Z")
    run = result["run"]
    if (not isinstance(run, dict) or set(run) != {"id", "attempt", "url"}
            or run != run_record(str(run.get("id")), str(run.get("attempt")))):
        raise ResultError("run must carry the id, attempt and the matching workflow attempt URL")
    if result["platform"] not in platforms:
        raise ResultError(f"unknown platform {result['platform']!r}")
    versions = result["versions"]
    if not isinstance(versions, dict) or set(versions) - {"interface", "manifest_sha256"}:
        raise ResultError("versions may hold only interface and manifest_sha256")
    if "interface" in versions and (type(versions["interface"]) is not int or versions["interface"] < 1):
        raise ResultError("interface version must be a positive integer")
    if "manifest_sha256" in versions and not re.fullmatch(r"[0-9a-f]{64}", str(versions["manifest_sha256"])):
        raise ResultError("manifest_sha256 must be a SHA-256 digest")
    environment = result["environment"]
    if (not isinstance(environment, dict) or set(environment) - set(ENVIRONMENT_KEYS)
            or not all(isinstance(value, str) and value for value in environment.values())):
        raise ResultError("environment holds only non-empty string values for known keys")
    cases = result["cases"]
    if not isinstance(cases, list) or not cases:
        raise ResultError("cases must be a non-empty array")
    seen = set()
    for case in cases:
        if not isinstance(case, dict) or set(case) - {"id", "status", "evidence", "reason", "feature"}:
            raise ResultError("case must be an object with known fields only")
        if not isinstance(case.get("id"), str) or not case["id"] or case["id"] in seen:
            raise ResultError(f"case id missing or duplicated: {case.get('id')!r}")
        seen.add(case["id"])
        if case.get("status") not in STATUSES:
            raise ResultError(f"{case['id']}: invalid status")
        if not str(case.get("evidence", "")).startswith("https://"):
            raise ResultError(f"{case['id']}: evidence must be an https URL")
        if "reason" in case and (not isinstance(case["reason"], str) or not case["reason"]):
            raise ResultError(f"{case['id']}: empty reason")
        if "feature" in case and (not isinstance(case["feature"], str) or not case["feature"]):
            raise ResultError(f"{case['id']}: empty feature")
    return result


def platform_names(matrix):
    return {platform["name"] for platform in matrix["platforms"]}


def result_identity(result):
    return (result["commit"], result["platform"], result["suite"],
            json.dumps(result["environment"], sort_keys=True))


def recase_run_url(result):
    run = result.get("run") if isinstance(result, dict) else None
    if not isinstance(run, dict) or set(run) != {"id", "attempt", "url"} or not isinstance(run["url"], str):
        return result
    try:
        expected = run_record(str(run["id"]), str(run["attempt"]))
    except ResultError:
        return result
    if run["url"].lower() == expected["url"].lower():
        result["run"] = expected
    return result


def load_results(root, platforms):
    results = []
    seen = set()
    for path in sorted(pathlib.Path(root).rglob("*.json")):
        document = json.loads(path.read_text(encoding="utf-8"))
        batch = document if isinstance(document, list) else [document]
        for result in batch:
            try:
                validate(recase_run_url(result), platforms)
            except ResultError as error:
                raise ResultError(f"{path}: {error}") from error
            identity = result_identity(result)
            if identity in seen:
                raise ResultError(f"{path}: duplicate result for {identity[1]} {identity[2]} at {identity[0]}")
            seen.add(identity)
            results.append(result)
    return results
