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
                mock.patch.object(build_xcframework, "prelink"),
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
        self.driver = self.build_dir / "test/conformance_driver/liblux_conformance_driver.a"
        self.fake = self.build_dir / "test/penumbra_interface/libpenumbra_fake_port.a"
        for path in (self.api, self.dependency, self.imported, self.unrelated, self.driver, self.fake):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        self.conformance = None

    @staticmethod
    def fragments(archives):
        return {
            "link": {
                "commandFragments": [
                    {
                        "role": "libraries",
                        "fragment": " ".join(shlex.quote(str(path)) for path in archives),
                    }
                ]
            }
        }

    def write_conformance_reply(self, archives):
        self.conformance = archives
        (self.reply / "conformance.json").write_text(
            json.dumps(self.fragments(archives)), encoding="utf-8")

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
                            {"name": "lux_apple_conformance_probe", "jsonFile": "conformance.json"},
                            {"name": "lux_conformance_driver", "jsonFile": "driver.json"},
                        ]
                    }
                ]
            },
            "api.json": {"artifacts": [{"path": str(self.api.relative_to(self.build_dir))}]},
            "driver.json": {"artifacts": [{"path": str(self.driver.relative_to(self.build_dir))}]},
            "conformance.json": self.fragments(self.conformance or []),
            "probe.json": self.fragments(archives),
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

    def test_the_official_themes_carry_their_schemes(self):
        source = pathlib.Path(__file__).resolve().parents[2]
        themes = {theme["path"]: theme for theme in build_xcframework.official_themes(source)["themes"]}
        self.assertEqual(themes["classic"]["schemes"], ["dark", "light"])
        self.assertEqual(themes["dawn"], {"id": "cat.lux.theme.dawn", "path": "dawn", "schemes": ["dark"]})

    def build_framework(self):
        source = pathlib.Path(__file__).resolve().parents[2]
        self.write_reply([self.api, self.dependency, self.imported])
        self.write_conformance_reply([self.driver, self.api, self.dependency, self.imported])
        names = {"-gU": {"_lux_player_create"}, "-u": set()}
        with (
            mock.patch.object(build_xcframework, "run") as run,
            mock.patch.object(build_xcframework, "symbol_names",
                              side_effect=lambda archives, selection: names[selection]),
            mock.patch.object(build_xcframework.subprocess, "check_output", return_value="26.5\n"),
        ):
            framework = build_xcframework.create_framework(
                source, self.build_dir.parent, "slice", "preset", "iphonesimulator", "ios-simulator", "arm64"
            )
        return framework, [call.args[0] for call in run.call_args_list]

    def test_framework_prelinks_the_link_closure_into_one_object(self):
        framework, commands = self.build_framework()
        slice_root = framework.parent
        merged = str(slice_root / "Lux.o")
        self.assertEqual(
            commands[2],
            ["xcrun", "ld", "-r", "-arch", "arm64", "-platform_version", "ios-simulator", "17.0", "26.5",
             "-exported_symbols_list", str(slice_root / "exports.txt"), "-o", merged, "-all_load",
             *map(str, sorted([self.api, self.dependency, self.imported]))],
        )
        self.assertEqual(commands[3], ["xcrun", "libtool", "-static", "-o", str(framework / "Lux"), merged])
        self.assertEqual((slice_root / "exports.txt").read_text(encoding="utf-8"), "_lux_player_create\n")
        self.assertTrue(
            (self.build_dir / ".cmake/api/v1/query/client-lux-xcframework/codemodel-v2").is_file()
        )
        self.assertEqual(commands[0], ["cmake", "--preset", "preset", "-DLUX_APPLE_ARCHIVE_PROBE=ON"])

    def test_build_includes_the_conformance_driver(self):
        _, commands = self.build_framework()
        self.assertEqual(
            commands[1],
            [
                "cmake",
                "--build",
                "--preset",
                "preset",
                "--target",
                "umbra_c_api",
                "lux_conformance_driver",
                "lux_apple_archive_probe",
                "lux_apple_conformance_probe",
            ],
        )

    def test_exports_are_the_c_api_and_what_the_driver_takes_from_the_engine(self):
        engine, driver = [self.api], [self.driver]
        names = {
            (self.api, "-gU"): {"_lux_player_create", "_lux_player_destroy", "driver_needs", "internal", "inline"},
            (self.driver, "-u"): {"driver_needs", "inline", "_printf"},
            (self.driver, "-gU"): {"inline", "_lux_conformance_advance"},
        }
        with mock.patch.object(build_xcframework, "symbol_names",
                               side_effect=lambda archives, selection: names[(archives[0], selection)]):
            self.assertEqual(
                build_xcframework.exported_symbols(engine, driver),
                ["_lux_player_create", "_lux_player_destroy", "driver_needs"],
            )

    def test_an_engine_without_the_c_api_is_rejected(self):
        with mock.patch.object(build_xcframework, "symbol_names", return_value={"internal"}):
            with self.assertRaisesRegex(RuntimeError, "no C API symbol"):
                build_xcframework.exported_symbols([self.api], [self.driver])

    def test_symbol_names_skip_member_headings_and_blank_lines(self):
        listing = "\nlibrary.a(first.o):\n_one\n\nlibrary.a(second.o):\n_two\n_one\n"
        with mock.patch.object(build_xcframework.subprocess, "check_output", return_value=listing) as output:
            self.assertEqual(build_xcframework.symbol_names([self.api], "-gU"), {"_one", "_two"})
        self.assertEqual(output.call_args.args[0], ["xcrun", "nm", "-gU", "-j", str(self.api)])

    def test_sanitizer_verification_checks_each_archive(self):
        with mock.patch.object(
            build_xcframework, "symbol_names", side_effect=[{"___tsan_read8"}, {"_malloc"}]
        ):
            with self.assertRaisesRegex(RuntimeError, "libumbra_base.a lacks thread"):
                build_xcframework.verify_sanitizer([self.api, self.dependency], "thread")

    def test_sanitizer_verification_rejects_the_other_runtime(self):
        with mock.patch.object(build_xcframework, "symbol_names", return_value={"___tsan_read8"}):
            with self.assertRaisesRegex(RuntimeError, "lacks address sanitizer instrumentation"):
                build_xcframework.verify_sanitizer([self.api], "address")

    def test_the_module_map_links_what_the_prelinked_object_needs(self):
        source = pathlib.Path(__file__).resolve().parents[2]
        module = (source / "tools/apple/module.modulemap").read_text(encoding="utf-8")
        self.assertIn('link "c++"', module)
        for framework in (
            "AudioToolbox",
            "AVFAudio",
            "AVFoundation",
            "AVKit",
            "CoreFoundation",
            "CoreGraphics",
            "CoreMedia",
            "CoreVideo",
            "Foundation",
            "MediaAccessibility",
            "QuartzCore",
            "UIKit",
            "VideoToolbox",
        ):
            self.assertIn(f'link framework "{framework}"', module)

    def test_conformance_framework_holds_only_what_the_driver_adds(self):
        source = pathlib.Path(__file__).resolve().parents[2]
        self.write_reply([self.api, self.dependency, self.imported])
        self.write_conformance_reply([self.driver, self.fake, self.api, self.dependency, self.imported])
        with mock.patch.object(build_xcframework, "run") as run:
            framework = build_xcframework.create_conformance_framework(
                source, self.build_dir.parent, "slice", "preset", "sdk", "ios", "arm64"
            )
        self.assertEqual(run.call_count, 1)
        self.assertEqual(
            run.call_args_list[0].args[0],
            ["xcrun", "libtool", "-static", "-o", str(framework / "LuxConformance"),
             *map(str, sorted([self.driver, self.fake]))],
        )
        self.assertEqual(
            (framework / "Headers/driver.h").read_bytes(),
            (source / "test/conformance_driver/include/lux_conformance/driver.h").read_bytes(),
        )
        self.assertIn('#include "driver.h"', (framework / "Headers/LuxConformance.h").read_text(encoding="utf-8"))
        module = (framework / "Modules/module.modulemap").read_text(encoding="utf-8")
        self.assertIn("framework module LuxConformance", module)
        self.assertIn('umbrella header "LuxConformance.h"', module)
        with (framework / "Info.plist").open("rb") as plist:
            metadata = plistlib.load(plist)
        self.assertEqual(metadata["CFBundleExecutable"], "LuxConformance")
        self.assertEqual(metadata["CFBundleIdentifier"], "cat.lux.sdk.conformance")
        self.assertFalse((framework / "PrivacyInfo.xcprivacy").exists())

    def test_conformance_driver_must_add_an_archive(self):
        self.write_reply([self.api, self.dependency])
        self.write_conformance_reply([self.driver, self.api, self.dependency])
        self.assertEqual(build_xcframework.conformance_archives(self.build_dir), [self.driver])
        self.write_reply([self.api, self.dependency, self.driver])
        with self.assertRaisesRegex(RuntimeError, "adds no archive"):
            build_xcframework.conformance_archives(self.build_dir)

    def test_missing_driver_archive_is_rejected(self):
        self.write_reply([self.api])
        self.write_conformance_reply([self.api, self.fake])
        with self.assertRaisesRegex(RuntimeError, "Conformance driver archive is missing"):
            build_xcframework.conformance_archives(self.build_dir)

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

    def test_only_the_test_target_depends_on_the_conformance_driver(self):
        package = (self.source / "tools/apple/swiftpm-consumer/Package.swift").read_text(encoding="utf-8")
        self.assertEqual(package.count('"LuxConformance"'), 2)
        self.assertIn(
            '.binaryTarget(name: "LuxConformance", path: "Frameworks/LuxConformance.xcframework")', package)
        self.assertIn('dependencies: ["LuxConsumer", "LuxPlayerUI", "Lux", "LuxConformance"],', package)
        products = package.split("products: [", 1)[1].split("],", 1)[0]
        self.assertNotIn("LuxConformance", products)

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
