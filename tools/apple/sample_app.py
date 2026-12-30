import argparse
import json
import pathlib
import re
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
for directory in (ROOT / "tools/conformance", ROOT / "tools/settings"):
    if str(directory) not in sys.path:
        sys.path.insert(0, str(directory))

import tv_icons

APP = pathlib.Path("antumbra/apps/apple-sample")
CONSUMER_PATH = "../../../build/apple/swiftpm-consumer"
PRODUCTS = frozenset({"LuxConsumer", "LuxPlayerUI"})
APP_IMPORTS = frozenset({
    "Foundation",
    "LuxConsumer",
    "LuxPlayerUI",
    "Observation",
    "SwiftUI",
    "UIKit",
})
TEST_IMPORTS = APP_IMPORTS | {"Network", "XCTest"}
NATIVE_SUFFIXES = frozenset({
    ".a", ".c", ".cc", ".cpp", ".cxx", ".dylib", ".framework", ".h", ".hpp",
    ".m", ".metal", ".mm", ".xcframework",
})
LOGIC_PATTERNS = (
    ("media framework type", r"\bAV(Asset|Player|SampleBuffer|Audio|PictureInPicture)\w*"),
    ("decoder or renderer type", r"\b(CADisplayLink|CMSampleBuffer|CVPixelBuffer|VT\w*Session)\b"),
    ("network stack type", r"\b(URLSession|URLRequest|NWConnection|NWListener)\b"),
    ("advertising SDK type", r"\bIMA[A-Z]\w*"),
    ("private C ABI call", r"\blux_[a-z0-9_]+\s*\("),
    ("playlist or manifest parsing", r"#EXT-X-|<MPD\b"),
    ("Objective-C runtime access", r"\b(NSClassFromString|NSSelectorFromString|dlopen|dlsym)\b"),
    ("layer tree access", r"\.sublayers\b"),
)
PLAYABLE_SUFFIXES = (".m3u8", ".mpd", ".mp4", ".mov", ".m4a", ".mp3")
PROTECTED_TAGS = frozenset({"cbcs", "cenc", "clearkey"})
PLATFORMS = ("ios", "tvos")
IMPORT = re.compile(
    r"^\s*(?:@\w+(?:\([^)]*\))?\s+)*import\s+"
    r"(?:(?:class|enum|func|let|protocol|struct|typealias|var)\s+)?(\w+)",
    re.MULTILINE)


def catalogue(root=ROOT):
    import manifest

    result = []
    for entry in manifest.load(root / "test/conformance/manifest.yaml", root)["entries"]:
        if entry["kind"] not in ("remote", "download"):
            continue
        url = entry["urls"][0]
        tags = entry.get("tags", [])
        if PROTECTED_TAGS.intersection(tags):
            continue
        if not url.split("?")[0].endswith(PLAYABLE_SUFFIXES):
            continue
        licence = entry.get("licence", {})
        result.append({
            "id": entry["id"],
            "title": entry["title"],
            "url": url,
            "mirrors": entry["urls"][1:],
            "tags": tags,
            "attribution": licence.get("attribution", ""),
        })
    return result


def settings(root=ROOT):
    import model
    from emitters.typescript import TypeScriptEmitter

    built = model.build(root / "settings/schema")
    emitter = TypeScriptEmitter({})
    result = []
    for setting in built.settings:
        platforms = [built.platforms[index] for index in setting.platforms]
        applicable = [name for name in PLATFORMS if name in platforms]
        if not applicable or setting.deprecated:
            continue
        descriptor = emitter.descriptor(setting)
        result.append({
            "key": descriptor["key"],
            "group": descriptor["group"],
            "control": descriptor["control"],
            "values": [entry["value"] for entry in descriptor["values"]],
            "rangeMessage": descriptor["rangeMessage"],
            "unit": descriptor["unit"],
            "description": descriptor["description"],
            "apply": descriptor["apply"],
            "secret": setting.format == "srt_streamid",
            "platforms": applicable,
        })
    return result


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n",
                    encoding="utf-8")


def prepare(root=ROOT, output=None):
    output = output or root / APP / "Generated"
    if output.exists():
        shutil.rmtree(output)
    output.mkdir(parents=True)
    write_json(output / "catalogue.json", catalogue(root))
    write_json(output / "settings.json", settings(root))
    icons = root / "antumbra/generated/apple"
    shutil.copytree(icons / "LuxIcons.xcassets", output / "LuxIcons.xcassets")
    shutil.copy2(icons / "icon_tokens.json", output)
    tv_icons.generate(output / "TVIcons.xcassets", root)
    shutil.copytree(root / "test/fixtures/apple_sample", output / "Fixtures",
                    ignore=shutil.ignore_patterns("*.sh"))
    return output


def swift_problems(path, text, allowed, logic):
    problems = []
    for name in IMPORT.findall(text):
        if name not in allowed:
            problems.append(f"{path}: imports {name}, which is not a public SDK "
                            "product or an allowed system framework")
    if not logic:
        return problems
    for description, pattern in LOGIC_PATTERNS:
        match = re.search(pattern, text)
        if match:
            line = text.count("\n", 0, match.start()) + 1
            problems.append(f"{path}:{line}: {description} "
                            f"({match.group(0).strip()}) belongs in the SDK")
    return problems


def project_problems(path, text):
    problems = []
    for name in re.findall(r"\bproductName\s*=\s*\"?([\w.-]+)\"?\s*;", text):
        if name not in PRODUCTS:
            problems.append(f"{path}: depends on the package product {name}")
    if "XCRemoteSwiftPackageReference" in text:
        problems.append(f"{path}: depends on a remote Swift package")
    references = re.findall(
        r"isa\s*=\s*XCLocalSwiftPackageReference;\s*relativePath\s*=\s*\"?([^\";]+)\"?;",
        text)
    if references != [CONSUMER_PATH]:
        problems.append(f"{path}: must reference only the Swift package at "
                        f"{CONSUMER_PATH}")
    for name in re.findall(r"\bpath\s*=\s*\"?([^\";]+)\"?\s*;", text):
        if pathlib.PurePosixPath(name).suffix in NATIVE_SUFFIXES:
            problems.append(f"{path}: links or compiles {name}")
    if re.search(r"\b(OTHER_LDFLAGS|SWIFT_OBJC_BRIDGING_HEADER)\b", text):
        problems.append(f"{path}: adds linker flags or a bridging header")
    return problems


def check(root=ROOT):
    app = root / APP
    problems = []
    projects = sorted(app.glob("*.xcodeproj/project.pbxproj"))
    if not projects:
        problems.append(f"{APP}: no Xcode project")
    for project in projects:
        problems += project_problems(project.relative_to(root).as_posix(),
                                     project.read_text(encoding="utf-8"))
    for path in sorted(app.rglob("*")):
        relative = path.relative_to(app)
        if relative.parts[0] == "Generated":
            continue
        name = path.relative_to(root).as_posix()
        if path.suffix in NATIVE_SUFFIXES:
            problems.append(f"{name}: native code and binaries belong in the SDK")
        elif path.suffix == ".swift":
            test = relative.parts[0] == "UITests"
            problems += swift_problems(
                name, path.read_text(encoding="utf-8"),
                TEST_IMPORTS if test else APP_IMPORTS, not test)
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=("prepare", "check"))
    parser.add_argument("--root", type=pathlib.Path, default=ROOT)
    args = parser.parse_args(argv)
    if args.command == "prepare":
        print(prepare(args.root))
        return 0
    problems = check(args.root)
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
