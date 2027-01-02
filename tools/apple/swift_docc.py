import argparse
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

import swift_package

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.append(str(ROOT / "tools/settings"))

import emitters
import generate
import model

BUNDLE_IDENTIFIER = "cat.lux.LuxConsumer"
REFERENCE_PREFIX = f"doc://{BUNDLE_IDENTIFIER}/documentation/{swift_package.MODULE}/"
CATALOGUE = pathlib.Path("Sources") / swift_package.MODULE / f"{swift_package.MODULE}.docc"
CORE_VIDEO_ATTACHMENT_MEMBERS = {
    "s:SY9CoreVideoAA30CVAttachmentValueRepresentable03RawD0RpzrlE08makeFromf10AttachmentD0yxSgAA0cfD0VFZ",
    "s:SY9CoreVideoAA30CVAttachmentValueRepresentable03RawD0RpzrlE013rawAttachmentD14RepresentationAA0cfD0Vvp",
}


def extract_symbol_graph(consumer, slice_name, output):
    output.mkdir(parents=True, exist_ok=True)
    arguments = swift_package.compiler_arguments(consumer, slice_name)
    subprocess.run(
        [
            swift_package.tool("swift-symbolgraph-extract"),
            *arguments,
            "-minimum-access-level", "public",
            "-output-dir", str(output),
        ],
        check=True,
    )


def inherited_paths(symbol_graph_directory):
    paths = set()
    attachment_paths = set()
    other_paths = set()
    for graph in symbol_graph_directory.glob(f"{swift_package.MODULE}*.symbols.json"):
        for symbol in json.loads(graph.read_text(encoding="utf-8"))["symbols"]:
            path = "/".join(symbol["pathComponents"])
            kind = symbol["kind"]["identifier"].rsplit(".", 1)[-1]
            identifier = symbol["identifier"]["precise"]
            origin, _, receiver = identifier.partition("::SYNTHESIZED::")
            if receiver and origin in CORE_VIDEO_ATTACHMENT_MEMBERS:
                attachment_paths.add(path)
                continue
            other_paths.add(path)
            if kind == "op" or symbol.get("docComment") is not None:
                paths.add(path)
    return paths | (attachment_paths - other_paths)


def without_kind_disambiguation(path):
    return re.sub(r"-swift\.[a-z.]+(?=/|$)", "", path)


def undocumented(coverage, inherited):
    missing = []
    for entry in coverage:
        if not entry["kind"]["isSymbol"] or entry["hasAbstract"]:
            continue
        reference = entry["referencePath"]
        if not reference.startswith(REFERENCE_PREFIX):
            continue
        path = reference[len(REFERENCE_PREFIX):]
        if without_kind_disambiguation(path) in inherited:
            continue
        missing.append(path)
    return sorted(set(missing))


def settings_pages():
    profile = generate.PROFILES["swift"]
    emitter = emitters.EMITTERS[profile["emitter"]](profile["options"])
    return emitter.documentation(
        model.build(ROOT / profile["schema"]), swift_package.MODULE)


def stage_catalogue(catalogue, workspace):
    staged = workspace / catalogue.name
    shutil.copytree(catalogue, staged)
    for name, text in settings_pages().items():
        with (staged / name).open("x", encoding="utf-8") as page:
            page.write(text)
    return staged


def run_docc(catalogue, symbol_graphs, workspace):
    output = workspace / "archive"
    subprocess.run(
        [
            swift_package.tool("docc"),
            "convert", str(catalogue),
            "--fallback-display-name", swift_package.MODULE,
            "--fallback-bundle-identifier", BUNDLE_IDENTIFIER,
            "--additional-symbol-graph-dir", str(symbol_graphs),
            "--analyze",
            "--warnings-as-errors",
            "--experimental-documentation-coverage",
            "--coverage-summary-level", "brief",
            "--output-path", str(output),
        ],
        check=True,
    )
    return json.loads((output / "documentation-coverage.json").read_text(encoding="utf-8"))


def check(consumer, slice_name, archive):
    with tempfile.TemporaryDirectory() as directory:
        workspace = pathlib.Path(directory)
        symbol_graphs = workspace / "symbol-graphs"
        extract_symbol_graph(consumer, slice_name, symbol_graphs)
        catalogue = stage_catalogue(consumer / CATALOGUE, workspace)
        coverage = run_docc(catalogue, symbol_graphs, workspace)
        missing = undocumented(coverage, inherited_paths(symbol_graphs))
        if archive:
            archive.mkdir(parents=True, exist_ok=True)
            subprocess.run(
                ["ditto", str(workspace / "archive"), str(archive)], check=True
            )
    if missing:
        raise SystemExit("Undocumented public symbols:\n" + "\n".join(missing))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--consumer", type=pathlib.Path, required=True)
    parser.add_argument("--slice", default="ios-simulator-arm64", choices=sorted(swift_package.SLICES))
    parser.add_argument("--archive", type=pathlib.Path)
    arguments = parser.parse_args()
    check(arguments.consumer, arguments.slice, arguments.archive)
    print("Every public LuxConsumer symbol has DocC documentation.")


if __name__ == "__main__":
    sys.exit(main())
