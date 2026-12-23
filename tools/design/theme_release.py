import argparse
import gzip
import hashlib
import io
import json
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tarfile

import check_themes

ROOT = pathlib.Path(__file__).resolve().parents[2]
CHECKSUMS = "theme-assets.sha256"
PLATFORMS = ("linux-x64", "macos-arm64")
VERSION = re.compile(r"^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?(\+[0-9A-Za-z.-]+)?$")
LIBRARY = re.compile(r"\.(a|dylib|so(\.[0-9]+)*)$")
SHARED = re.compile(r"\.(dylib|so(\.[0-9]+)*)$")
INSTALLED = "vcpkg_installed"


class ReleaseError(Exception):
    pass


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def bundle_assets(root):
    entries, problems = check_themes.read_index(root)
    if problems:
        raise ReleaseError("\n".join(problems))
    assets = {}
    for identifier, folder in entries:
        manifest = root / check_themes.THEMES / folder / "theme.json"
        try:
            version = json.loads(manifest.read_text(encoding="utf-8")).get("version")
        except (OSError, ValueError, AttributeError) as error:
            raise ReleaseError(f"{check_themes.THEMES}/{folder}/theme.json: {error}") from error
        if not isinstance(version, str) or not VERSION.match(version):
            raise ReleaseError(f"{check_themes.THEMES}/{folder}/theme.json has no usable version")
        assets[f"{identifier}-{version}.luxtheme"] = check_themes.output_path(root, folder, ".luxtheme")
    return assets


def host_asset(platform):
    return f"lux-theme-{platform}.tar.gz"


def build_bundles(root, tool, output):
    problems = check_themes.run(root, tool)
    if problems:
        raise ReleaseError("\n".join(problems))
    output.mkdir(parents=True, exist_ok=True)
    for name, committed in bundle_assets(root).items():
        asset = output / name
        shutil.copyfile(committed, asset)
        result = subprocess.run(
            [tool, "check", "--strict", str(asset)],
            capture_output=True, text=True, check=False)
        if result.returncode != 0:
            raise ReleaseError(f"lux-theme check --strict {name} exited with {result.returncode}\n{result.stderr}")


def link_command(build):
    result = subprocess.run(
        ["ninja", "-C", str(build), "-t", "commands", "lux-theme"],
        capture_output=True, text=True, check=False)
    lines = result.stdout.strip().splitlines()
    if result.returncode != 0 or not lines:
        raise ReleaseError(f"ninja cannot list the commands that build lux-theme: {result.stderr.strip()}")
    return lines[-1]


def linked_ports(command, build):
    installed = (build / INSTALLED).resolve()
    libraries = []
    for token in shlex.split(command):
        if not LIBRARY.search(token):
            continue
        path = (build / token).resolve()
        if path.is_relative_to(installed):
            libraries.append(path.relative_to(installed))
    owners = {}
    for listing in sorted((installed / "vcpkg/info").glob("*.list")):
        port = listing.name.split("_")[0]
        for line in listing.read_text(encoding="utf-8").splitlines():
            owners[line] = port
    ports = {}
    for library in libraries:
        relative = library.as_posix()
        if SHARED.search(relative):
            raise ReleaseError(f"lux-theme links the shared library {relative}, so it would not run elsewhere")
        if relative not in owners:
            raise ReleaseError(f"no vcpkg port lists {relative}")
        ports[owners[relative]] = library.parts[0]
    return {
        port: installed / triplet / "share" / port / "copyright"
        for port, triplet in sorted(ports.items())
    }


def add_member(archive, name, data, mode):
    member = tarfile.TarInfo(name)
    member.size = len(data)
    member.mode = mode
    archive.addfile(member, io.BytesIO(data))


def pack_host_tool(root, tool, licences, platform, output):
    folder = f"lux-theme-{platform}"
    output.mkdir(parents=True, exist_ok=True)
    missing = [port for port, path in licences.items() if not path.is_file()]
    if missing:
        raise ReleaseError(f"no licence text for {', '.join(missing)}")
    with (output / host_asset(platform)).open("wb") as raw:
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as compressed:
            with tarfile.open(fileobj=compressed, mode="w", format=tarfile.USTAR_FORMAT) as archive:
                add_member(archive, f"{folder}/lux-theme", pathlib.Path(tool).read_bytes(), 0o755)
                add_member(archive, f"{folder}/LICENSE", (root / "LICENSE").read_bytes(), 0o644)
                for port, path in licences.items():
                    add_member(archive, f"{folder}/licences/{port}.txt", path.read_bytes(), 0o644)


def content_problems(root, directory, platforms):
    bundles = bundle_assets(root)
    expected = set(bundles) | {host_asset(platform) for platform in platforms}
    present = {path.name for path in directory.iterdir() if path.name != CHECKSUMS}
    problems = [f"{name} is missing" for name in sorted(expected - present)]
    problems.extend(f"{name} is not a release asset" for name in sorted(present - expected))
    for name, committed in bundles.items():
        if name in present and (directory / name).read_bytes() != committed.read_bytes():
            problems.append(f"{name} differs from {check_themes.THEMES}/{committed.name}")
    return problems


def checksum_lines(directory):
    return "".join(
        f"{digest(path)}  {path.name}\n"
        for path in sorted(directory.iterdir())
        if path.name != CHECKSUMS)


def seal(root, directory, platforms):
    problems = content_problems(root, directory, platforms)
    if problems:
        raise ReleaseError("\n".join(problems))
    (directory / CHECKSUMS).write_text(checksum_lines(directory), encoding="utf-8", newline="\n")


def verify(root, directory, platforms):
    problems = content_problems(root, directory, platforms)
    listing = directory / CHECKSUMS
    if not listing.is_file():
        problems.append(f"{CHECKSUMS} is missing")
    elif not problems and listing.read_text(encoding="utf-8") != checksum_lines(directory):
        problems.append(f"{CHECKSUMS} does not match the attached files")
    if problems:
        raise ReleaseError("\n".join(problems))


def parse(argv):
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest="command", required=True)
    bundles = commands.add_parser("bundles", help="copy every official bundle under its release name")
    bundles.add_argument("--tool", required=True)
    host = commands.add_parser("host-tool", help="archive lux-theme with the licences of what it links")
    host.add_argument("--tool", required=True)
    host.add_argument("--build-dir", required=True, type=pathlib.Path)
    host.add_argument("--platform", required=True, choices=PLATFORMS)
    for name, description in (("seal", "check the set of assets and write its checksum list"),
                              ("verify", "check the set of assets against its checksum list")):
        command = commands.add_parser(name, help=description)
        command.add_argument("--platform", action="append", required=True, choices=PLATFORMS)
    for command in commands.choices.values():
        command.add_argument("--output", required=True, type=pathlib.Path)
    return parser.parse_args(argv)


def main(argv):
    arguments = parse(argv)
    try:
        if arguments.command == "bundles":
            build_bundles(ROOT, arguments.tool, arguments.output)
        elif arguments.command == "host-tool":
            build = arguments.build_dir.resolve()
            licences = linked_ports(link_command(build), build)
            pack_host_tool(ROOT, arguments.tool, licences, arguments.platform, arguments.output)
        elif arguments.command == "seal":
            seal(ROOT, arguments.output, arguments.platform)
        else:
            verify(ROOT, arguments.output, arguments.platform)
    except ReleaseError as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
