import argparse
import difflib
import hashlib
import json
import pathlib
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request


ROOT = pathlib.Path(__file__).resolve().parents[2]
GOLDEN = ROOT / "test/umbra/ads/fixtures/iab_vast/corpus.json"
BASE_URL = "https://raw.githubusercontent.com"
VOCABULARY_KEYS = frozenset({
    "adType", "apiFramework", "codec", "delivery", "duration", "event", "offset", "registry",
    "skipOffset", "type", "version"})
MAX_SAMPLE_BYTES = 1_048_576
FETCH_ATTEMPTS = 3


class CorpusError(Exception):
    pass


def digest(value):
    if not value:
        return value
    return "sha256:" + hashlib.sha256(value.encode("utf-8")).hexdigest()[:16]


def redact(value, key=None):
    if isinstance(value, dict):
        return {name: redact(item, name) for name, item in value.items()}
    if isinstance(value, list):
        return [redact(item, key) for item in value]
    if isinstance(value, str) and key not in VOCABULARY_KEYS:
        return digest(value)
    return value


def load_golden(path):
    return json.loads(path.read_text(encoding="utf-8"))


def sample_path(directory, name):
    relative = pathlib.PurePosixPath(name)
    if relative.is_absolute() or ".." in relative.parts:
        raise CorpusError(f"{name}: sample name leaves the corpus directory")
    return directory.joinpath(*relative.parts)


def verify_bytes(name, body, expected):
    actual = hashlib.sha256(body).hexdigest()
    if actual != expected:
        raise CorpusError(f"{name}: sha256 is {actual}, expected {expected}")


def download(url):
    request = urllib.request.Request(url, headers={"User-Agent": "Lux ad conformance check"})
    for attempt in range(1, FETCH_ATTEMPTS + 1):
        try:
            with urllib.request.urlopen(request, timeout=30) as response:
                body = response.read(MAX_SAMPLE_BYTES + 1)
            if len(body) > MAX_SAMPLE_BYTES:
                raise CorpusError(f"{url}: response is larger than {MAX_SAMPLE_BYTES} bytes")
            return body
        except (OSError, urllib.error.URLError) as error:
            if attempt == FETCH_ATTEMPTS:
                raise CorpusError(f"{url}: {error}") from error
            time.sleep(attempt * 2)


def fetch(golden, directory, get=download):
    for name, sample in sorted(golden["samples"].items()):
        target = sample_path(directory, name)
        url = "/".join((BASE_URL, golden["repository"], golden["commit"],
                        urllib.parse.quote(name)))
        body = get(url)
        verify_bytes(name, body, sample["sha256"])
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(body)


def dump_model(executable, directory, path):
    completed = subprocess.run(
        [str(executable), str(directory), str(path)], capture_output=True, text=True,
        encoding="utf-8", timeout=60, check=False)
    if completed.returncode != 0:
        raise CorpusError(f"parser exit {completed.returncode}: {completed.stderr.strip()}")
    return json.loads(completed.stdout)


def render(value):
    return json.dumps(value, indent=1, sort_keys=True).splitlines()


def check(golden, directory, parse):
    failures = []
    for name, sample in sorted(golden["samples"].items()):
        try:
            path = sample_path(directory, name)
            verify_bytes(name, path.read_bytes(), sample["sha256"])
            actual = redact(parse(path))
        except (CorpusError, OSError) as error:
            failures.append(f"{name}: {error}")
            continue
        if actual != sample["model"]:
            difference = difflib.unified_diff(
                render(sample["model"]), render(actual), "golden", "parsed", lineterm="")
            failures.append("\n".join([f"{name}: model differs", *difference]))
    return failures


def record(golden, directory, parse):
    samples = {}
    for name, sample in sorted(golden["samples"].items()):
        path = sample_path(directory, name)
        verify_bytes(name, path.read_bytes(), sample["sha256"])
        samples[name] = {"sha256": sample["sha256"], "model": redact(parse(path))}
    return {**golden, "samples": samples}


def encode(golden):
    return json.dumps(golden, indent=1, sort_keys=True) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=("fetch", "check", "record"))
    parser.add_argument("--samples", required=True, type=pathlib.Path)
    parser.add_argument("--dump", type=pathlib.Path)
    parser.add_argument("--golden", type=pathlib.Path, default=GOLDEN)
    arguments = parser.parse_args(argv)
    if arguments.command != "fetch" and arguments.dump is None:
        parser.error(f"{arguments.command} needs --dump")
    try:
        golden = load_golden(arguments.golden)
        if arguments.command == "fetch":
            fetch(golden, arguments.samples)
            print(f"Fetched {len(golden['samples'])} samples")
            return 0
        directory = arguments.samples.resolve()
        executable = arguments.dump.resolve()

        def parse(path):
            return dump_model(executable, directory, path)

        if arguments.command == "record":
            arguments.golden.write_text(
                encode(record(golden, directory, parse)), encoding="utf-8")
            return 0
        failures = check(golden, directory, parse)
    except (CorpusError, OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    for failure in failures:
        print(failure, file=sys.stderr)
    print(f"{len(golden['samples']) - len(failures)} of {len(golden['samples'])} samples match")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
