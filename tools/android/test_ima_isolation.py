import json
import pathlib
import re
import tomllib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
ARTEFACT = "com.google.ads.interactivemedia.v3:interactivemedia"
DESUGAR_ARTEFACT = "com.android.tools:desugar_jdk_libs"
DESUGAR_ALIAS = "test-desugar-jdk-libs"


class ImaIsolationTest(unittest.TestCase):
    def reviewed(self):
        policy = json.loads((ROOT / "tools/ci/licence_policy.json").read_text(encoding="utf-8"))
        return next(entry for entry in policy["reviewed_platform_sdks"] if entry["artefact"] == ARTEFACT)

    def test_the_catalogue_pins_the_reviewed_version(self):
        catalogue = (ROOT / "antumbra/android/gradle/libs.versions.toml").read_text(encoding="utf-8")

        self.assertIn(f'\nima = "{self.reviewed()["version"]}"\n', catalogue)
        self.assertIn(f'module = "{ARTEFACT}"', catalogue)

    def test_only_the_reviewed_module_links_the_sdk(self):
        builds = [
            *(ROOT / "antumbra").rglob("*.gradle.kts"),
            *(ROOT / "test").rglob("*.gradle.kts"),
        ]
        linking = sorted(
            build.parent.relative_to(ROOT).as_posix()
            for build in builds
            if re.search(r"libs\.ima\b|interactivemedia", build.read_text(encoding="utf-8"))
        )

        self.assertEqual(linking, [self.reviewed()["module"]])

    def test_no_module_depends_on_the_provider_module(self):
        for build in (ROOT / "antumbra/android").glob("*/build.gradle.kts"):
            self.assertNotIn('project(":ima")', build.read_text(encoding="utf-8"), build)

    def test_desugaring_version_matches_the_test_exception(self):
        policy = json.loads((ROOT / "tools/ci/licence_policy.json").read_text(encoding="utf-8"))
        reviewed = next(
            entry for entry in policy["reviewed_test_dependencies"]
            if entry["artefact"] == DESUGAR_ARTEFACT
        )
        catalogue = tomllib.loads(
            (ROOT / "antumbra/android/gradle/libs.versions.toml").read_text(encoding="utf-8")
        )
        self.assertEqual(catalogue["versions"][DESUGAR_ALIAS], reviewed["version"])
        self.assertEqual(catalogue["libraries"][DESUGAR_ALIAS], {
            "module": DESUGAR_ARTEFACT,
            "version": {"ref": DESUGAR_ALIAS},
        })

    def test_only_the_ima_module_can_enable_desugaring(self):
        uses_desugaring = re.compile(
            r"coreLibraryDesugaring|desugar_jdk_libs|libs\.test\.desugar\.jdk\.libs",
            re.IGNORECASE,
        )
        build_files = [*(ROOT / "antumbra").rglob("*.gradle*"), *(ROOT / "test").rglob("*.gradle*")]
        uses = sorted(
            build.relative_to(ROOT).as_posix()
            for build in build_files
            if build.is_file() and uses_desugaring.search(build.read_text(encoding="utf-8"))
        )
        self.assertEqual(uses, ["antumbra/android/ima/build.gradle.kts"])


if __name__ == "__main__":
    unittest.main()
