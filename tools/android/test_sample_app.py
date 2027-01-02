import json
import pathlib
import re
import unittest
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parents[2]
SAMPLE = ROOT / "antumbra/apps/android-sample"
TV_BANNER = SAMPLE / "src/tv/res/drawable/tv_banner.xml"
TV_LAUNCHER_ICON = SAMPLE / "src/tv/res/drawable/tv_launcher_icon.xml"
ANDROID = "{http://schemas.android.com/apk/res/android}"

LUX_IMPORTS = re.compile(r"^[ \t]*import[ \t]+(cat\.lux\.[\w.*]+)", re.MULTILINE)
PUBLIC_PACKAGES = {"cat.lux", "cat.lux.compose", "cat.lux.core", "cat.lux.settings"}
NATIVE_TYPES = {"LuxBindings", "LuxNative", "LuxUiBindings", "LuxUiNative", "NativeBindings"}


def internal_imports(source):
    for qualified_name in LUX_IMPORTS.findall(source):
        package, name = qualified_name.rsplit(".", 1)
        if package not in PUBLIC_PACKAGES or name in NATIVE_TYPES or name == "*":
            yield qualified_name


def launcher_categories(manifest):
    return {
        category.get(ANDROID + "name")
        for entry in manifest.findall("application/activity/intent-filter")
        if any(action.get(ANDROID + "name") == "android.intent.action.MAIN"
               for action in entry.findall("action"))
        for category in entry.findall("category")
    }


class SampleAppTest(unittest.TestCase):
    def test_reference_embedder_imports_only_the_public_android_sdk(self):
        sources = sorted((SAMPLE / "src").rglob("*.kt"))
        self.assertTrue(sources)
        for source in sources:
            with self.subTest(source=source.relative_to(ROOT)):
                self.assertEqual(list(internal_imports(source.read_text(encoding="utf-8"))), [])

    def test_thin_embedder_check_rejects_jni_and_port_imports(self):
        self.assertEqual(list(internal_imports(
            "import cat.lux.core.LuxPlayer\n"
            "import cat.lux.core.LuxNative as Native\n"
            "import cat.lux.port.AndroidHttpProvider\n"
            "import cat.lux.core.*\n"
        )), ["cat.lux.core.LuxNative", "cat.lux.port.AndroidHttpProvider", "cat.lux.core.*"])

    def test_each_apk_declares_only_its_own_launcher(self):
        for variant, expected_categories in (
            ("main", set()),
            ("mobile", {"android.intent.category.LAUNCHER"}),
            ("tv", {"android.intent.category.LEANBACK_LAUNCHER"}),
        ):
            with self.subTest(variant=variant):
                manifest = ET.parse(SAMPLE / f"src/{variant}/AndroidManifest.xml").getroot()
                self.assertEqual(launcher_categories(manifest), expected_categories)
                activity = manifest.find("application/activity")
                self.assertEqual(activity.get(ANDROID + "name"), "cat.lux.sample.MainActivity")
                if variant != "tv":
                    application = manifest.find("application")
                    self.assertIsNone(application.get(ANDROID + "banner"))
                    self.assertIsNone(application.get(ANDROID + "icon"))

    def test_tv_apk_requires_leanback_and_supports_remotes_without_touch(self):
        manifest = ET.parse(SAMPLE / "src/tv/AndroidManifest.xml").getroot()
        features = {
            entry.get(ANDROID + "name"): entry.get(ANDROID + "required")
            for entry in manifest.findall("uses-feature")
        }
        self.assertEqual(features["android.software.leanback"], "true")
        self.assertEqual(features["android.hardware.touchscreen"], "false")
        application = manifest.find("application")
        self.assertEqual(application.get(ANDROID + "banner"), "@drawable/tv_banner")
        self.assertEqual(application.get(ANDROID + "icon"), "@drawable/tv_launcher_icon")

    def test_tv_launcher_assets_use_the_wordmark_and_xhdpi_dimensions(self):
        for asset, width, height in ((TV_BANNER, "160dp", "90dp"), (TV_LAUNCHER_ICON, "80dp", "80dp")):
            with self.subTest(asset=asset.name):
                layers = ET.parse(asset).getroot()
                size = layers.find("item/shape/size")
                self.assertEqual(size.get(ANDROID + "width"), width)
                self.assertEqual(size.get(ANDROID + "height"), height)
                self.assertIn("@drawable/tv_banner_wordmark",
                              [item.get(ANDROID + "drawable") for item in layers.findall("item")])
        build = (SAMPLE / "build.gradle.kts").read_text(encoding="utf-8")
        self.assertIn('"../../tools/site/branding/wordmark.json"', build)
        self.assertIn('"drawable/tv_banner_wordmark.xml"', build)
        wordmark = json.loads((ROOT / "tools/site/branding/wordmark.json").read_text(encoding="utf-8"))
        self.assertTrue(wordmark["path"])
        self.assertGreater(wordmark["width"], 0)
        self.assertGreater(wordmark["height"], 0)
