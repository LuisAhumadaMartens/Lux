import argparse
import json
import pathlib
import subprocess
import sys
import tempfile

import swift_package

BUNDLE_IDENTIFIER = "cat.lux.LuxConsumer"
REFERENCE_PREFIX = f"doc://{BUNDLE_IDENTIFIER}/documentation/{swift_package.MODULE}/"
CATALOGUE = pathlib.Path("Sources") / swift_package.MODULE / f"{swift_package.MODULE}.docc"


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
    for graph in symbol_graph_directory.glob(f"{swift_package.MODULE}*.symbols.json"):
        for symbol in json.loads(graph.read_text(encoding="utf-8"))["symbols"]:
            kind = symbol["kind"]["identifier"].rsplit(".", 1)[-1]
            if kind == "op" or symbol.get("docComment") is not None:
                paths.add("/".join(symbol["pathComponents"]))
    return paths


def undocumented(coverage, inherited):
    missing = []
    for entry in coverage:
        if not entry["kind"]["isSymbol"] or entry["hasAbstract"]:
            continue
        reference = entry["referencePath"]
        if not reference.startswith(REFERENCE_PREFIX):
            continue
        path = reference[len(REFERENCE_PREFIX):]
        if path in inherited:
            continue
        missing.append(path)
    return sorted(set(missing))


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
        coverage = run_docc(consumer / CATALOGUE, symbol_graphs, workspace)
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
