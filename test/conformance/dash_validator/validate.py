import argparse
import collections
import functools
import http.server
import json
import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import threading
import xml.etree.ElementTree as ET

GENERATOR = pathlib.Path(__file__).resolve().parents[1] / "generators" / "dash_muxer.sh"
FIXTURES = ("segment-template", "segment-timeline", "segment-list", "segment-base")
DRIVEN = ("segment-template", "segment-timeline")
MPD = "{urn:mpeg:dash:schema:mpd:2011}"
PROFILE_FLAGS = {
    "urn:mpeg:dash:profile:full:2011": [],
    "urn:mpeg:dash:profile:isoff-on-demand:2011": ["-isoondemand"],
}
SCHEMA_TEST = "Schematron Validation"

Box = collections.namedtuple("Box", "kind offset size")
Representation = collections.namedtuple(
    "Representation", "identifier flags pieces initialization index")
Findings = collections.namedtuple("Findings", "errors warnings")


def boxes(data):
    result = []
    offset = 0
    while offset < len(data):
        if offset + 8 > len(data):
            raise ValueError(f"truncated box header at byte {offset}")
        size, kind = struct.unpack_from(">I4s", data, offset)
        if size < 8 or offset + size > len(data):
            raise ValueError(f"invalid box size at byte {offset}")
        result.append(Box(kind.decode("latin-1"), offset, size))
        offset += size
    return result


def byte_range(text):
    first, last = text.split("-")
    return int(first), int(last)


def range_problems(media, initialization, index):
    layout = boxes(media)
    indexes = [box for box in layout if box.kind == "sidx"]
    if len(indexes) != 1:
        return [f"expected one top-level sidx box, found {len(indexes)}"]
    sidx = indexes[0]
    problems = []
    actual = (sidx.offset, sidx.offset + sidx.size - 1)
    if index != actual:
        problems.append(f"indexRange {index[0]}-{index[1]} is not the sidx box "
                        f"{actual[0]}-{actual[1]}")
    header = [box.kind for box in layout if box.offset < sidx.offset]
    if header != ["ftyp", "moov"] or initialization != (0, sidx.offset - 1):
        problems.append(f"Initialization range {initialization[0]}-{initialization[1]} is not "
                        f"the ftyp and moov boxes before the sidx box")
    return problems


def seconds(duration):
    match = re.fullmatch(r"PT([0-9.]+)S", duration)
    if not match:
        raise ValueError(f"unsupported duration {duration}")
    return f"{float(match.group(1)):g}"


def representations(path):
    root = ET.parse(path).getroot()
    profile = PROFILE_FLAGS[root.get("profiles")]
    minimum_buffer = seconds(root.get("minBufferTime"))
    result = []
    for adaptation in root.iter(f"{MPD}AdaptationSet"):
        for element in adaptation.findall(f"{MPD}Representation"):
            attributes = {**adaptation.attrib, **element.attrib}
            flags = ["-minbuffertime", minimum_buffer, "-bandwidth", attributes["bandwidth"],
                     "-width", attributes.get("width", "0"),
                     "-height", attributes.get("height", "0")]
            if "sar" in attributes:
                horizontal, vertical = attributes["sar"].split(":")
                flags += ["-sarx", horizontal, "-sary", vertical]
            if "startWithSAP" in attributes:
                flags += ["-startwithsap", attributes["startWithSAP"]]
            channels = element.find(f"{MPD}AudioChannelConfiguration")
            flags += [*profile, "-codecs", attributes["codecs"], "-audiochvalue",
                      "0" if channels is None else channels.get("value")]
            initialization = None
            index = None
            segment_list = element.find(f"{MPD}SegmentList")
            segment_base = element.find(f"{MPD}SegmentBase")
            if segment_list is not None:
                names = [segment_list.find(f"{MPD}Initialization").get("sourceURL")]
                names += [url.get("media")
                          for url in segment_list.findall(f"{MPD}SegmentURL")]
            elif segment_base is not None:
                names = [element.findtext(f"{MPD}BaseURL")]
                index = byte_range(segment_base.get("indexRange"))
                initialization = byte_range(
                    segment_base.find(f"{MPD}Initialization").get("range"))
                flags += ["-indexrange", segment_base.get("indexRange")]
            else:
                raise ValueError("expected a SegmentList or SegmentBase representation")
            pieces = [path.parent / name for name in names]
            result.append(Representation(attributes["id"], flags, pieces, initialization, index))
    return result


def one_line(text):
    return " ".join(text.replace("###", " ").split())


def checker_findings(output):
    findings = Findings([], [])
    for line in output.split("\n"):
        message = one_line(line)
        if "error" in message.lower():
            findings.errors.append(message)
        elif "warning" in message.lower():
            findings.warnings.append(message)
    return findings


def report_tests(node):
    if isinstance(node, dict):
        if "state" in node and "messages" in node:
            yield node
        for value in node.values():
            yield from report_tests(value)
    elif isinstance(node, list):
        for value in node:
            yield from report_tests(value)


def driver_findings(report):
    findings = Findings([], [])
    schema_passed = False
    for test in report_tests(report["entries"]):
        failures = [one_line(message[1:]) for message in test["messages"]
                    if message.startswith("\u2717")]
        warnings = [one_line(message[1:]) for message in test["messages"]
                    if message.startswith("!")]
        if test["state"] == "FAIL" and not failures:
            failures = [f"{test['test']} failed"]
        findings.errors.extend(failures)
        findings.warnings.extend(warnings)
        if test["test"] == SCHEMA_TEST and test["state"] == "PASS":
            schema_passed = True
    if not schema_passed:
        findings.errors.append("the MPD schema and Schematron validation did not pass")
    if report["verdict"] not in ("PASS", "WARN") and not findings.errors:
        findings.errors.append(f"the validator verdict is {report['verdict']}")
    return findings


def run_driver(validator, url, segments):
    command = ["php", str(validator / "Utils" / "Process_cli.php"), "--autodetect"]
    if segments:
        command += ["--segments", "--unlimited"]
    result = subprocess.run(command + [url], capture_output=True, text=True, check=False,
                            timeout=300)
    start = result.stdout.find("{")
    if result.returncode != 0 or start < 0:
        raise RuntimeError(f"the validator failed for {url}: {result.stderr[-2000:]}")
    return json.loads(result.stdout[start:])


def segments(representation):
    data = [piece.read_bytes() for piece in representation.pieces]
    if representation.initialization is None:
        return data
    end = representation.initialization[1] + 1
    return [data[0][:end], data[0][end:]]


def run_checker(validator, representation, directory):
    assembled = directory / "assembled.mp4"
    information = directory / "segments.txt"
    configuration = directory / "configuration.txt"
    media = segments(representation)
    assembled.write_bytes(b"".join(media))
    information.write_text("".join(f"{number} {len(data)}\n"
                                   for number, data in enumerate(media)), encoding="ascii")
    arguments = [str(assembled), "-infofile", str(information), *representation.flags]
    configuration.write_text("".join(f"{argument}\n" for argument in arguments),
                             encoding="ascii")
    checker = validator / "ISOSegmentValidator" / "public" / "linux" / "bin" / "ValidateMP4.exe"
    result = subprocess.run(
        [str(checker), "-logconsole", "-atomxml", "-configfile", str(configuration)],
        cwd=directory, capture_output=True, text=True, check=False, timeout=120)
    log = directory / "stderr.txt"
    findings = checker_findings(log.read_bytes().decode("utf-8", errors="replace")
                                if log.is_file() else result.stderr)
    if result.returncode != 0:
        findings.errors.append(f"ValidateMP4 exited with {result.returncode}")
    atoms = directory / "atominfo.xml"
    parsed = len(re.findall(r"<moof\b", atoms.read_text(encoding="utf-8", errors="replace"))
                 ) if atoms.is_file() else 0
    fragments = sum(box.kind == "moof" for box in boxes(assembled.read_bytes()))
    if fragments == 0 or parsed != fragments:
        findings.errors.append(f"ValidateMP4 parsed {parsed} of {fragments} movie fragments")
    return findings


class Handler(http.server.SimpleHTTPRequestHandler):
    requested = None

    def log_message(self, template, *arguments):
        if self.requested is not None:
            self.requested.add(self.path.lstrip("/"))


def check_fixture(validator, name, mpd, url, requested):
    driven = name in DRIVEN
    requested.clear()
    report = run_driver(validator, url, driven)
    findings = driver_findings(report)
    media = {path.name for path in mpd.parent.iterdir() if path != mpd}
    if driven:
        unused = {file for file in media if f"{name}/{file}" not in requested}
    else:
        referenced = set()
        for representation in representations(mpd):
            referenced.update(piece.name for piece in representation.pieces)
            if representation.index is not None:
                findings.errors.extend(range_problems(representation.pieces[0].read_bytes(),
                                                      representation.initialization,
                                                      representation.index))
            with tempfile.TemporaryDirectory() as directory:
                checked = run_checker(validator, representation, pathlib.Path(directory))
            findings.errors.extend(checked.errors)
            findings.warnings.extend(checked.warnings)
        unused = media - referenced
    if unused:
        findings.errors.append("files never validated: " + ", ".join(sorted(unused)))
    return report, findings


def first_line(command):
    return subprocess.run(command, capture_output=True, text=True,
                          check=True).stdout.splitlines()[0]


def main():
    parser = argparse.ArgumentParser(
        description="Check the generated DASH fixtures with the DASH-IF conformance validator.")
    parser.add_argument("--validator", type=pathlib.Path, default=pathlib.Path("/opt/validator"))
    parser.add_argument("--output", type=pathlib.Path, help="directory for the JSON reports")
    options = parser.parse_args()
    validator = options.validator.resolve()
    print("validator", first_line(["git", "-C", str(validator), "rev-parse", "HEAD"]))
    print(first_line(["ffmpeg", "-version"]))
    failed = False
    with tempfile.TemporaryDirectory() as root:
        root = pathlib.Path(root)
        for name in FIXTURES:
            (root / name).mkdir()
            subprocess.run(["bash", str(GENERATOR), str(root / name / f"{name}.mpd")], check=True)
        Handler.requested = set()
        server = http.server.ThreadingHTTPServer(
            ("127.0.0.1", 0), functools.partial(Handler, directory=str(root)))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            for name in FIXTURES:
                url = f"http://127.0.0.1:{server.server_address[1]}/{name}/{name}.mpd"
                report, findings = check_fixture(validator, name, root / name / f"{name}.mpd",
                                                 url, Handler.requested)
                failed = failed or bool(findings.errors)
                print(f"{name}: {'FAIL' if findings.errors else 'PASS'}, "
                      f"{len(findings.errors)} errors, {len(findings.warnings)} warnings")
                for error in findings.errors:
                    print("  error:", error)
                for warning, count in collections.Counter(findings.warnings).items():
                    print(f"  warning ({count}):", warning)
                if options.output:
                    options.output.mkdir(parents=True, exist_ok=True)
                    (options.output / f"{name}.json").write_text(json.dumps(
                        {"report": report, **findings._asdict()}, indent=2), encoding="utf-8")
        finally:
            server.shutdown()
            server.server_close()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
