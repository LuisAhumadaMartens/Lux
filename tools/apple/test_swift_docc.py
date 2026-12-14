import json
import pathlib
import tempfile
import unittest

import swift_docc

PREFIX = swift_docc.REFERENCE_PREFIX


def entry(path, symbol=True, abstract=False):
    return {
        "kind": {"isSymbol": symbol},
        "hasAbstract": abstract,
        "referencePath": PREFIX + path,
    }


class UndocumentedTest(unittest.TestCase):
    def test_reports_symbols_without_an_abstract(self):
        coverage = [entry("LuxPlayer/play()"), entry("LuxPlayer/pause()", abstract=True)]
        self.assertEqual(swift_docc.undocumented(coverage, set()), ["LuxPlayer/play()"])

    def test_ignores_pages_that_are_not_symbols(self):
        coverage = [entry("LuxError/Equatable-Implementations", symbol=False)]
        self.assertEqual(swift_docc.undocumented(coverage, set()), [])

    def test_ignores_inherited_symbols(self):
        coverage = [entry("LuxError/localizedDescription")]
        self.assertEqual(swift_docc.undocumented(coverage, {"LuxError/localizedDescription"}), [])

    def test_ignores_other_modules(self):
        coverage = [{"kind": {"isSymbol": True}, "hasAbstract": False, "referencePath": "doc://other/documentation/Other/Thing"}]
        self.assertEqual(swift_docc.undocumented(coverage, set()), [])

    def test_lists_each_symbol_once_in_order(self):
        coverage = [entry("B"), entry("A"), entry("B")]
        self.assertEqual(swift_docc.undocumented(coverage, set()), ["A", "B"])


class InheritedPathsTest(unittest.TestCase):
    def test_collects_operators_and_symbols_with_inherited_documentation(self):
        graph = {
            "symbols": [
                {"kind": {"identifier": "swift.op"}, "pathComponents": ["LuxEvent", "!=(_:_:)"]},
                {"kind": {"identifier": "swift.property"}, "pathComponents": ["LuxError", "localizedDescription"], "docComment": {"lines": []}},
                {"kind": {"identifier": "swift.method"}, "pathComponents": ["LuxPlayer", "play()"]},
            ]
        }
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            (root / "LuxConsumer.symbols.json").write_text(json.dumps(graph), encoding="utf-8")
            self.assertEqual(
                swift_docc.inherited_paths(root),
                {"LuxEvent/!=(_:_:)", "LuxError/localizedDescription"},
            )


class CatalogueTest(unittest.TestCase):
    def test_every_extension_file_names_an_existing_module_path(self):
        catalogue = pathlib.Path(__file__).resolve().parent / "swiftpm-consumer" / swift_docc.CATALOGUE
        for page in catalogue.glob("*.md"):
            heading = page.read_text(encoding="utf-8").splitlines()[0]
            self.assertTrue(heading.startswith("# ``LuxConsumer"), page.name)
            self.assertTrue(heading.endswith("``"), page.name)

    def test_extension_files_carry_an_abstract(self):
        catalogue = pathlib.Path(__file__).resolve().parent / "swiftpm-consumer" / swift_docc.CATALOGUE
        for page in catalogue.glob("*.md"):
            lines = page.read_text(encoding="utf-8").splitlines()
            self.assertGreater(len(lines), 2, page.name)
            self.assertEqual(lines[1], "", page.name)
            self.assertTrue(lines[2].strip(), page.name)


if __name__ == "__main__":
    unittest.main()
