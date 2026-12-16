import argparse
import os
import pathlib
import re
import subprocess
import sys
import tempfile

VSWHERE = pathlib.Path(
    os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
    "Microsoft Visual Studio", "Installer", "vswhere.exe")
VC_TOOLS_COMPONENT = "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
ARCHITECTURES = ("x64", "x86", "arm64", "x86_x64", "x86_arm64", "x64_x86",
                 "x64_arm64")
TOOLSET = re.compile(r"\A[0-9]+\.[0-9]+(\.[0-9]+)?\Z")


class MsvcEnvError(Exception):
    pass


def parse_set_output(text):
    variables = {}
    for line in text.splitlines():
        name, separator, value = line.partition("=")
        if not separator or not name or name.startswith(" "):
            continue
        variables[name] = value
    return variables


def by_upper_name(variables):
    return {name.upper(): (name, value) for name, value in variables.items()}


def environment_changes(before, after):
    old = by_upper_name(before)
    changes = {}
    for key, (name, value) in sorted(by_upper_name(after).items()):
        if key == "PATH":
            continue
        if key not in old or old[key][1] != value:
            changes[name] = value
    return changes


def path_key(entry):
    return entry.strip().rstrip("\\/").casefold()


BUNDLED_CMAKE = path_key(r"CommonExtensions\Microsoft\CMake\CMake\bin")


def bundled_cmake(entry):
    return path_key(entry).replace("/", "\\").endswith(BUNDLED_CMAKE)


def split_path(value):
    return [entry for entry in value.split(";") if entry.strip()]


def new_path_entries(before, after):
    old = {path_key(entry)
           for entry in split_path(by_upper_name(before).get("PATH", ("", ""))[1])}
    entries = []
    for entry in split_path(by_upper_name(after).get("PATH", ("", ""))[1]):
        key = path_key(entry)
        if key not in old and not bundled_cmake(entry):
            old.add(key)
            entries.append(entry.strip())
    return entries


def github_path_lines(entries):
    return list(reversed(entries))


def github_env_lines(changes):
    lines = []
    for name, value in changes.items():
        if "\n" in value or "\r" in value:
            raise MsvcEnvError(f"{name} holds a line break")
        lines.append(f"{name}={value}")
    return lines


def select_toolset(requested, installed):
    if not TOOLSET.match(requested):
        raise MsvcEnvError(f"toolset {requested!r} is not a version such as 14.52")
    matches = sorted(version for version in installed
                     if version == requested or version.startswith(requested + "."))
    if not matches:
        available = ", ".join(sorted(installed)) or "none"
        raise MsvcEnvError(
            f"MSVC toolset {requested} is not installed; installed toolsets: "
            f"{available}")
    return matches[-1]


def installed_toolsets(installation):
    tools = pathlib.Path(installation, "VC", "Tools", "MSVC")
    if not tools.is_dir():
        return []
    return [child.name for child in tools.iterdir() if child.is_dir()]


def find_installation(vswhere):
    if not vswhere.is_file():
        raise MsvcEnvError(f"vswhere.exe was not found at {vswhere}")
    result = subprocess.run(
        [str(vswhere), "-latest", "-products", "*", "-requires",
         VC_TOOLS_COMPONENT, "-property", "installationPath"],
        capture_output=True, text=True, check=False)
    installation = result.stdout.strip().splitlines()
    if result.returncode != 0 or not installation:
        raise MsvcEnvError("vswhere.exe found no Visual Studio installation with "
                           "the MSVC x64 tools")
    return installation[0]


def read_environment(prefix=""):
    with tempfile.TemporaryDirectory() as temp:
        output = pathlib.Path(temp, "environment.txt")
        command = f'{prefix}set > "{output}"'
        result = subprocess.run(f'cmd.exe /d /u /s /c "{command}"',
                                capture_output=True, check=False)
        log = result.stdout.decode("utf-8", errors="replace") + \
            result.stderr.decode("utf-8", errors="replace")
        if result.returncode != 0 or "[ERROR:" in log or not output.is_file():
            raise MsvcEnvError(f"{command} failed:\n{log}")
        return parse_set_output(
            output.read_bytes().decode("utf-16-le").lstrip("\ufeff"))


def load_environment(architecture, toolset, vswhere=VSWHERE):
    installation = find_installation(vswhere)
    version = select_toolset(toolset, installed_toolsets(installation))
    vcvarsall = pathlib.Path(installation, "VC", "Auxiliary", "Build",
                             "vcvarsall.bat")
    before = read_environment()
    after = read_environment(
        f'call "{vcvarsall}" {architecture} -vcvars_ver={version} && ')
    return version, environment_changes(before, after), new_path_entries(
        before, after)


def append_lines(path, lines):
    with open(path, "a", encoding="utf-8", newline="\n") as stream:
        for line in lines:
            stream.write(line + "\n")


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Load the MSVC developer environment into a GitHub job.")
    parser.add_argument("--arch", choices=ARCHITECTURES, default="x64")
    parser.add_argument("--toolset", required=True)
    args = parser.parse_args(argv)
    env_file = os.environ.get("GITHUB_ENV")
    path_file = os.environ.get("GITHUB_PATH")
    if not env_file or not path_file:
        print("GITHUB_ENV and GITHUB_PATH must be set", file=sys.stderr)
        return 2
    try:
        version, changes, entries = load_environment(args.arch, args.toolset)
        env_lines = github_env_lines(changes)
    except MsvcEnvError as error:
        print(f"::error::{error}", file=sys.stderr)
        return 1
    append_lines(env_file, env_lines)
    append_lines(path_file, github_path_lines(entries))
    print(f"MSVC {version} {args.arch}: {len(changes)} variables, "
          f"{len(entries)} path entries")
    return 0


if __name__ == "__main__":
    sys.exit(main())
