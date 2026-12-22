import json
import pathlib
import plistlib
import shlex
import tempfile
import unittest
from unittest import mock

import build_xcframework


class FrameworkContentsTest(unittest.TestCase):
    def test_framework_contains_metadata_and_c_api_header_dependencies(self):
        source = pathlib.Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory(dir=source) as directory:
            root = pathlib.Path(directory)
            archive = root / "preset" / "library.a"
            archive.parent.mkdir()
            archive.touch()
            with (
                mock.patch.object(build_xcframework, "run"),
                mock.patch.object(build_xcframework, "archive_closure", return_value=[archive]),
            ):
                framework = build_xcframework.create_framework(
                    source, root, "slice", "preset", "sdk", "ios", "arm64"
                )
            with (framework / "Info.plist").open("rb") as plist:
                self.assertEqual(plistlib.load(plist)["CFBundleExecutable"], "Lux")
            for name in ("abi.h", "c_api.h", "error_codes.h"):
                self.assertEqual(
                    (framework / "Headers" / name).read_bytes(),
                    (source / "umbra/c_api/include/umbra/c_api" / name).read_bytes(),
                )


class ArchiveClosureTest(unittest.TestCase):
    def setUp(self):
        source = pathlib.Path(__file__).resolve().parents[2]
        self.directory = tempfile.TemporaryDirectory(dir=source)
        self.addCleanup(self.directory.cleanup)
        self.build_dir = pathlib.Path(self.directory.name) / "preset"
        self.reply = self.build_dir / ".cmake/api/v1/reply"
        self.reply.mkdir(parents=True)
        self.api = self.build_dir / "umbra/c_api/libumbra_c_api.a"
        self.dependency = self.build_dir / "umbra/base/libumbra_base.a"
        self.imported = self.build_dir / "vcpkg_installed/triplet/lib/lib absl.a"
        self.unrelated = self.build_dir / "umbra/text/libumbra_text.a"
        for path in (self.api, self.dependency, self.imported, self.unrelated):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()

    def write_reply(self, archives):
        data = {
            "index.json": {
                "reply": {"client-lux-xcframework": {"codemodel-v2": {"jsonFile": "model.json"}}}
            },
            "model.json": {
                "configurations": [
                    {
                        "targets": [
                            {"name": "lux_apple_archive_probe", "jsonFile": "probe.json"},
                            {"name": "umbra_c_api", "jsonFile": "api.json"},
                        ]
                    }
                ]
            },
            "api.json": {"artifacts": [{"path": str(self.api.relative_to(self.build_dir))}]},
            "probe.json": {
                "link": {
                    "commandFragments": [
                        {
                            "role": "libraries",
                            "fragment": " ".join(shlex.quote(str(path)) for path in archives),
                        }
                    ]
                }
            },
        }
        for name, value in data.items():
            filename = "index-2026.json" if name == "index.json" else name
            (self.reply / filename).write_text(json.dumps(value), encoding="utf-8")

    def test_only_linked_archives_are_included_and_deduplicated(self):
        self.write_reply(
            [self.api.relative_to(self.build_dir), self.dependency, self.imported, self.dependency]
        )
        self.assertEqual(
            build_xcframework.archive_closure(self.build_dir),
            sorted([self.api, self.dependency, self.imported]),
        )

    def test_framework_libtool_uses_link_closure(self):
        source = pathlib.Path(__file__).resolve().parents[2]
        self.write_reply([self.api, self.dependency, self.imported])
        with mock.patch.object(build_xcframework, "run") as run:
            build_xcframework.create_framework(
                source, self.build_dir.parent, "slice", "preset", "sdk", "ios", "arm64"
            )
        self.assertEqual(
            run.call_args_list[2].args[0][5:],
            list(map(str, sorted([self.api, self.dependency, self.imported]))),
        )
        self.assertTrue(
            (self.build_dir / ".cmake/api/v1/query/client-lux-xcframework/codemodel-v2").is_file()
        )
        self.assertEqual(
            run.call_args_list[0].args[0],
            ["cmake", "--preset", "preset", "-DLUX_APPLE_ARCHIVE_PROBE=ON"],
        )

    def test_missing_dependency_is_rejected(self):
        self.write_reply([self.api, self.dependency])
        self.dependency.unlink()
        with self.assertRaisesRegex(RuntimeError, "Static libraries are missing"):
            build_xcframework.archive_closure(self.build_dir)

    def test_missing_api_archive_is_rejected(self):
        self.write_reply([self.dependency])
        with self.assertRaisesRegex(RuntimeError, "C API archive is missing"):
            build_xcframework.archive_closure(self.build_dir)


class SwiftUiPackageTest(unittest.TestCase):
    source = pathlib.Path(__file__).resolve().parents[2]

    def test_generated_sources_for_the_swiftui_target_exist(self):
        for name in build_xcframework.GENERATED_SWIFT:
            self.assertTrue((self.source / "antumbra/generated" / name).is_file(), name)

    def test_package_declares_the_swiftui_product_and_target(self):
        package = (self.source / "tools/apple/swiftpm-consumer/Package.swift").read_text(encoding="utf-8")
        self.assertIn('.library(name: "LuxPlayerUI", targets: ["LuxPlayerUI"])', package)
        self.assertIn('.target(name: "LuxPlayerUI"', package)
        sources = self.source / "tools/apple/swiftpm-consumer/Sources/LuxPlayerUI"
        self.assertTrue(any(sources.glob("*.swift")))

    def test_swiftui_sources_carry_no_comments(self):
        sources = self.source / "tools/apple/swiftpm-consumer/Sources/LuxPlayerUI"
        for path in sources.glob("*.swift"):
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                self.assertNotIn("//", line.replace("://", ""), f"{path.name}:{number}")

    def test_apple_slices_build_the_headless_ui(self):
        presets = json.loads((self.source / "CMakePresets.json").read_text(encoding="utf-8"))
        configure = {entry["name"]: entry for entry in presets["configurePresets"]}
        self.assertIs(configure["apple-xcframework"]["cacheVariables"]["LUX_BUILD_UI"], True)
        for name, entry in configure.items():
            if name.startswith("apple-") and "LUX_BUILD_UI" in entry.get("cacheVariables", {}):
                self.assertIs(entry["cacheVariables"]["LUX_BUILD_UI"], True, name)


if __name__ == "__main__":
    unittest.main()
