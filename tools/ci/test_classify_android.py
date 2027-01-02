import unittest

from classify_android import is_android_input, touches_android, touches_sample


class ClassifyAndroidTest(unittest.TestCase):
    def test_android_and_engine_paths_select_the_android_jobs(self):
        for path in (".github/workflows/android.yml", "antumbra/android/core/build.gradle.kts",
                     "antumbra/apps/android-sample/build.gradle.kts", "tools/site/demo/presets.json",
                     "antumbra/generated/Abi.kt",
                     "tools/android/check_elf_alignment.py", "tools/android/emulator_tests.py",
                     "test/android/CMakeLists.txt", "test/umbra/base/json_test.cc",
                     "test/conformance/generators/frame_numbered.sh",
                     "test/conformance/manifest.yaml", "tools/conformance/assets.py",
                     "tools/conformance/manifest.py", "tools/conformance/yaml_subset.py",
                     "test/umbra/ui/golden/idle.json",
                     "test/umbra/settings/parser_test.cc", "test/umbra_base_smoke_test.cc",
                     "tools/ci/classify_android.py",
                     "tools/ci/require_android_jobs.py", "umbra/pipeline/adaptive_source.cc",
                     "penumbra/interface/include/player.h", "penumbra/protocol/live.h",
                     "penumbra/android/capability/probe_report.cc",
                     "penumbra/reference_player/codec_string.cc",
                     "test/penumbra_android_capability/instrumented_jni.cc",
                     "test/penumbra_android_captions/instrumented_jni.cc",
                     "penumbra/android/video/video_decoder.cc",
                     "penumbra/reference_player/player.cc",
                     "test/penumbra_android_video/instrumented_jni.cc",
                     "cmake/toolchains/android-vcpkg.cmake", "CMakeLists.txt", "vcpkg.json",
                     "tools/layering/allowlist.json",
                     "penumbra/android/jni_http_stack.cc",
                     "test/penumbra_android/instrumented/source_test.cc",
                     "test/penumbra_conformance/transport_suite.cc",
                     "test/penumbra_interface/fake_port.cc",
                     "test/penumbra_desktop/http_test_server.cc",
                     "perf/budgets.yaml", "tools/perf/budgets.py",
                     "test/fixtures/media_error_codes.txt",
                     "test/fixtures/web/mse_conformance/audio-aac.mp4",
                     "docs/architecture/android-packaging.md"):
            with self.subTest(path=path):
                self.assertTrue(is_android_input(path))

    def test_unrelated_paths_do_not_select_the_android_jobs(self):
        for path in ("penumbra/apple/Sources/Player.swift", "penumbra/desktop/player.cc",
                     "docs/process.md", "web/player.mjs", ".github/workflows/apple.yml",
                     "tools/androidish/run.py", "antumbra/apps/lux-cli/main.cc",
                     "tools/apple/x.py", "test/umbra/text/ttml_test.cc",
                     "test/umbra/base_extra/x.cc",
                     "test/penumbra_desktop/port_test.cc"):
            with self.subTest(path=path):
                self.assertFalse(is_android_input(path))

    def test_mixed_changes_and_unknown_diffs(self):
        self.assertTrue(touches_android(["docs/process.md", "tools/android/x.py"]))
        self.assertFalse(touches_android(["docs/process.md", "web/player.mjs"]))
        self.assertTrue(touches_android(None))
        self.assertTrue(touches_android([]))

    def test_sample_changes_select_the_sample_emulator(self):
        self.assertTrue(touches_sample(["antumbra/apps/android-sample/src/main/MainActivity.kt"]))
        self.assertFalse(touches_sample(["antumbra/android/core/src/main/Lux.kt"]))
        self.assertTrue(touches_sample(None))
        self.assertTrue(touches_sample([]))


if __name__ == "__main__":
    unittest.main()
