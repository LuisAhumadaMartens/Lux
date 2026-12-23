import argparse
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile


DISTRIBUTION_PREFIX = "https://services.gradle.org/distributions/"
WRAPPER_JAR = pathlib.Path("gradle/wrapper/gradle-wrapper.jar")
WRAPPER_PROPERTIES = pathlib.Path("gradle/wrapper/gradle-wrapper.properties")
WRAPPER_MAIN_CLASS = "org/gradle/wrapper/GradleWrapperMain.class"
DEFAULT_PROJECT = pathlib.Path(__file__).resolve().parents[2] / "antumbra" / "android"


class BootstrapError(Exception):
    pass


def read_properties(path):
    values = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        values[key.strip()] = value.strip().replace("\\:", ":")
    return values


def pinned_distribution(project):
    properties = read_properties(project / WRAPPER_PROPERTIES)
    url = properties.get("distributionUrl", "")
    digest = properties.get("distributionSha256Sum", "").lower()
    if not url.startswith(DISTRIBUTION_PREFIX) or not url.endswith(".zip"):
        raise BootstrapError(f"distributionUrl must be a zip under {DISTRIBUTION_PREFIX}")
    if len(digest) != 64 or any(c not in "0123456789abcdef" for c in digest):
        raise BootstrapError("distributionSha256Sum must be a SHA-256 digest")
    return url, digest


def sha256_of(path):
    hasher = hashlib.sha256()
    with open(path, "rb") as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            hasher.update(chunk)
    return hasher.hexdigest()


def download(url, destination):
    with urllib.request.urlopen(url, timeout=120) as response, open(destination, "wb") as stream:
        shutil.copyfileobj(response, stream)


def extract(archive, destination):
    root = destination.resolve()
    with zipfile.ZipFile(archive) as bundle:
        for member in bundle.infolist():
            target = (destination / member.filename).resolve()
            if target != root and root not in target.parents:
                raise BootstrapError(f"archive member escapes the destination: {member.filename}")
        bundle.extractall(destination)
        for member in bundle.infolist():
            mode = member.external_attr >> 16
            if mode & 0o111 and not member.is_dir():
                (destination / member.filename).chmod(mode & 0o777)


def find_gradle(directory):
    candidates = sorted(directory.glob("*/bin/gradle"))
    if len(candidates) != 1:
        raise BootstrapError("the distribution does not hold exactly one bin/gradle")
    return candidates[0]


def prepare_distribution(cache, url, digest, fetch):
    ready = cache / digest
    if ready.is_dir():
        return find_gradle(ready)
    cache.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="bootstrap-", dir=cache))
    try:
        archive = work / "distribution.zip"
        fetch(url, archive)
        actual = sha256_of(archive)
        if actual != digest:
            raise BootstrapError(f"distribution checksum mismatch: expected {digest}, got {actual}")
        unpacked = work / "unpacked"
        unpacked.mkdir()
        extract(archive, unpacked)
        find_gradle(unpacked)
        try:
            unpacked.rename(ready)
        except OSError:
            if not ready.is_dir():
                raise
        return find_gradle(ready)
    finally:
        shutil.rmtree(work, ignore_errors=True)


def generate_wrapper_jar(gradle, destination):
    with tempfile.TemporaryDirectory(prefix="wrapper-") as scratch:
        scratch = pathlib.Path(scratch)
        (scratch / "settings.gradle").write_text("", encoding="utf-8")
        result = subprocess.run(
            [str(gradle), "--no-daemon", "--console=plain", "--quiet", "wrapper"],
            cwd=scratch,
            check=False,
        )
        if result.returncode != 0:
            raise BootstrapError(f"gradle wrapper exited with {result.returncode}")
        produced = scratch / WRAPPER_JAR
        if not produced.is_file():
            raise BootstrapError("gradle wrapper did not produce gradle-wrapper.jar")
        with zipfile.ZipFile(produced) as bundle:
            if WRAPPER_MAIN_CLASS not in bundle.namelist():
                raise BootstrapError("generated jar lacks GradleWrapperMain")
        destination.parent.mkdir(parents=True, exist_ok=True)
        staged = destination.with_name(destination.name + ".tmp")
        shutil.copyfile(produced, staged)
        os.replace(staged, destination)


def bootstrap(project, cache, fetch=download):
    destination = project / WRAPPER_JAR
    if destination.is_file():
        return False
    url, digest = pinned_distribution(project)
    gradle = prepare_distribution(cache, url, digest, fetch)
    generate_wrapper_jar(gradle, destination)
    return True


def default_cache():
    home = os.environ.get("GRADLE_USER_HOME") or str(pathlib.Path.home() / ".gradle")
    return pathlib.Path(home) / "lux-wrapper-bootstrap"


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Create the untracked gradle-wrapper.jar from the checksum-pinned Gradle distribution."
    )
    parser.add_argument("project", nargs="?", type=pathlib.Path, default=DEFAULT_PROJECT)
    parser.add_argument("--cache", type=pathlib.Path, default=None)
    args = parser.parse_args(argv)
    try:
        created = bootstrap(args.project.resolve(), args.cache or default_cache())
    except (BootstrapError, OSError, zipfile.BadZipFile) as error:
        print(f"bootstrap_gradle_wrapper: {error}", file=sys.stderr)
        return 1
    if created:
        print(f"created {args.project / WRAPPER_JAR}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
