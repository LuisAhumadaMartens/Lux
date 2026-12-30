import json
import pathlib
import re
import unittest
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parents[2]
SAMPLE = ROOT / "antumbra/apps/android-sample/src/main"
ANDROID = "{http://schemas.android.com/apk/res/android}"

LUX_IMPORTS = re.compile(r"^[ \t]*import[ \t]+(cat\.lux\.[\w.*]+)", re.MULTILINE)
PUBLIC_PACKAGES = {"cat.lux", "cat.lux.compose", "cat.lux.core", "cat.lux.settings"}
NATIVE_TYPES = {"LuxBindings", "LuxNative", "LuxUiBindings", "LuxUiNative", "NativeBindings"}


def internal_imports(source):
    for qualified_name in LUX_IMPORTS.findall(source):
        package, name = qualified_name.rsplit(".", 1)
        if package not in PUBLIC_PACKAGES or name in NATIVE_TYPES or name == "*":
            yield qualified_name


class SampleAppTest(unittest.TestCase):
    def test_reference_embedder_imports_only_the_public_android_sdk(self):
        sources = sorted((SAMPLE / "kotlin").rglob("*.kt"))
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

    def test_app_can_be_launched_on_phone_and_tv(self):
        manifest = ET.parse(SAMPLE / "AndroidManifest.xml").getroot()
        activities = manifest.findall("application/activity")
        launcher_categories = {
            category.get(ANDROID + "name")
            for activity in activities
            for entry in activity.findall("intent-filter")
            if any(action.get(ANDROID + "name") == "android.intent.action.MAIN"
                   for action in entry.findall("action"))
            for category in entry.findall("category")
        }
        self.assertEqual(launcher_categories, {
            "android.intent.category.LAUNCHER",
            "android.intent.category.LEANBACK_LAUNCHER",
        })
        optional_features = {
            entry.get(ANDROID + "name")
            for entry in manifest.findall("uses-feature")
            if entry.get(ANDROID + "required") == "false"
        }
        self.assertIn("android.hardware.touchscreen", optional_features)
        banner = manifest.find("application").get(ANDROID + "banner")
        self.assertEqual(banner, "@drawable/tv_banner")
        self.assertTrue((SAMPLE / "res/drawable/tv_banner.xml").is_file())

    def test_tv_banner_draws_the_brand_wordmark(self):
        layers = ET.parse(SAMPLE / "res/drawable/tv_banner.xml").getroot()
        self.assertIn("@drawable/tv_banner_wordmark",
                      [item.get(ANDROID + "drawable") for item in layers.findall("item")])
        build = (SAMPLE.parents[1] / "build.gradle.kts").read_text(encoding="utf-8")
        self.assertIn('"../../tools/site/branding/wordmark.json"', build)
        self.assertIn('"drawable/tv_banner_wordmark.xml"', build)
        wordmark = json.loads((ROOT / "tools/site/branding/wordmark.json").read_text(encoding="utf-8"))
        self.assertTrue(wordmark["path"])
        self.assertGreater(wordmark["width"], 0)
        self.assertGreater(wordmark["height"], 0)
