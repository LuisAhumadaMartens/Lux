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


def symbol(precise, path, kind, **metadata):
    return {
        "identifier": {"precise": precise},
        "pathComponents": path.split("/"),
        "kind": {"identifier": f"swift.{kind}"},
        **metadata,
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
    def inherited(self, symbols):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            (root / "LuxConsumer.symbols.json").write_text(
                json.dumps({"symbols": symbols}), encoding="utf-8")
            return swift_docc.inherited_paths(root)

    def test_collects_operators_and_symbols_with_inherited_documentation(self):
        inherited = self.inherited([
            symbol("operator", "LuxEvent/!=(_:_:)", "op"),
            symbol("description", "LuxError/localizedDescription", "property", docComment={"lines": []}),
            symbol("play", "LuxPlayer/play()", "method"),
        ])
        self.assertEqual(inherited, {"LuxEvent/!=(_:_:)", "LuxError/localizedDescription"})

    def test_core_video_attachments_require_synthesised_symbol_identity(self):
        inherited = self.inherited([
            symbol(
                "s:SY9CoreVideoAA30CVAttachmentValueRepresentable03RawD0RpzrlE08makeFromf10AttachmentD0yxSgAA0cfD0VFZ"
                "::SYNTHESIZED::s:11LuxConsumer0A8SettingsO14AbrLlEstimatorO",
                "LuxSettings/AbrLlEstimator/makeFromRawAttachmentValue(_:)", "type.method"),
            symbol(
                "s:SY9CoreVideoAA30CVAttachmentValueRepresentable03RawD0RpzrlE013rawAttachmentD14RepresentationAA0cfD0Vvp"
                "::SYNTHESIZED::s:11LuxConsumer0A8SettingsO14AbrLlEstimatorO",
                "LuxSettings/AbrLlEstimator/rawAttachmentValueRepresentation", "property"),
            symbol(
                "s:11LuxConsumer0A6PlayerC32rawAttachmentValueRepresentationSivp",
                "LuxPlayer/rawAttachmentValueRepresentation", "property"),
        ])
        coverage = [
            entry("LuxSettings/AbrLlEstimator-swift.enum/makeFromRawAttachmentValue(_:)"),
            entry("LuxSettings/AbrLlEstimator-swift.enum/rawAttachmentValueRepresentation"),
            entry("LuxPlayer/rawAttachmentValueRepresentation"),
        ]
        self.assertEqual(swift_docc.undocumented(coverage, inherited),
                         ["LuxPlayer/rawAttachmentValueRepresentation"])

    def test_authored_symbol_at_an_inherited_path_still_requires_documentation(self):
        path = "LuxSettings/AbrLlEstimator/rawAttachmentValueRepresentation"
        inherited = self.inherited([
            symbol(
                "s:SY9CoreVideoAA30CVAttachmentValueRepresentable03RawD0RpzrlE013rawAttachmentD14RepresentationAA0cfD0Vvp"
                "::SYNTHESIZED::s:11LuxConsumer0A8SettingsO14AbrLlEstimatorO", path, "property"),
            symbol("authored", path, "property"),
        ])
        self.assertEqual(swift_docc.undocumented([entry(path)], inherited), [path])


class KindDisambiguationTest(unittest.TestCase):
    def test_matches_inherited_members_of_a_disambiguated_type(self):
        coverage = [entry("LuxSettings/AbrMode-swift.enum/!=(_:_:)"), entry("LuxSettings/AbrMode-swift.enum/own()")]
        inherited = {"LuxSettings/AbrMode/!=(_:_:)"}
        self.assertEqual(swift_docc.undocumented(coverage, inherited), ["LuxSettings/AbrMode-swift.enum/own()"])


class StagedCatalogueTest(unittest.TestCase):
    def test_adds_the_setting_pages_to_a_copy_of_the_catalogue(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            catalogue = root / "source" / "LuxConsumer.docc"
            catalogue.mkdir(parents=True)
            (catalogue / "LuxPlayer.md").write_text("kept", encoding="utf-8")
            staged = swift_docc.stage_catalogue(catalogue, root)
            self.assertEqual((staged / "LuxPlayer.md").read_text(encoding="utf-8"), "kept")
            self.assertTrue((staged / "LuxSettings.md").is_file())
            self.assertEqual([page.name for page in catalogue.iterdir()], ["LuxPlayer.md"])

    def test_refuses_to_overwrite_a_committed_page(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            catalogue = root / "source" / "LuxConsumer.docc"
            catalogue.mkdir(parents=True)
            (catalogue / "LuxSettings.md").write_text("mine", encoding="utf-8")
            with self.assertRaises(FileExistsError):
                swift_docc.stage_catalogue(catalogue, root)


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
