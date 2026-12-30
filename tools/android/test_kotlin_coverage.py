import pathlib
import tempfile
import unittest
from unittest import mock

import kotlin_coverage


class KotlinCoverageTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.directory = pathlib.Path(temporary.name)

    def write(self, name, content):
        path = self.directory / name
        path.write_text(content, encoding="utf-8")
        return path

    def assert_report_fails(self, constant, value, message):
        with mock.patch.object(kotlin_coverage, constant, value):
            with self.assertRaisesRegex(RuntimeError, message):
                kotlin_coverage.report()

    def test_committed_report_is_current(self):
        kotlin_coverage.check_report(kotlin_coverage.report())

    def test_check_rejects_a_bound_member_missing_from_instrumented_tests(self):
        original = kotlin_coverage.ANDROID_DIRECTORY
        sources = list(original.glob("*/src/androidTest/**/*.kt"))
        for source in sources:
            target = self.directory / source.relative_to(original)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(source.read_text(encoding="utf-8"), encoding="utf-8")

        cases = (
            ("LuxPlayerPlaybackTest.kt", "player.seeking", "false", "state.seeking",
             r"Player bindings missing from instrumented Kotlin tests: seeking \(LuxPlayer\.seeking\)"),
            ("LuxMediaBindingsTest.kt", "track.kind", "LuxTextTrackKind.Captions", "control.kind",
             r"TextTrack bindings missing from instrumented Kotlin tests: kind \(LuxTextTrack\.kind\)"),
        )
        with mock.patch.object(kotlin_coverage, "ANDROID_DIRECTORY", self.directory), mock.patch(
            "sys.argv", ["kotlin_coverage.py", "--check"]
        ):
            kotlin_coverage.main()
            for name, access, replacement, unrelated, message in cases:
                with self.subTest(access=access):
                    target = next(self.directory / path.relative_to(original) for path in sources if path.name == name)
                    content = target.read_text(encoding="utf-8")
                    self.assertIn(access, content)
                    self.assertTrue(any(unrelated in path.read_text(encoding="utf-8") for path in sources))
                    target.write_text(content.replace(access, replacement), encoding="utf-8")
                    try:
                        with self.assertRaisesRegex(RuntimeError, message):
                            kotlin_coverage.main()
                    finally:
                        target.write_text(content, encoding="utf-8")

    def test_instrumented_references_ignore_unit_tests_comments_and_strings(self):
        for path, source in (
            ("core/src/androidTest/kotlin/Example.kt", '''
                val player: LuxPlayer = LuxPlayer(context)
                player.volume = 0.5
                assertTrue(player.paused == false)
                player.fastSeek(4.0)
                // player.seekToLive()
                /* player.play() */
                /* /* nested Kotlin comment */ player.dateAtMillis(1.0) } */
                player.pause()
                val diagnostic = "player.targetLatency"
                val playlist = """player.dateAtMillis(1.0)"""
            '''),
            ("core/src/test/kotlin/Example.kt", "player.canPlayType(type)"),
        ):
            target = self.directory / path
            target.parent.mkdir(parents=True)
            target.write_text(source, encoding="utf-8")

        self.assertEqual(
            kotlin_coverage.instrumented_references(self.directory),
            {"LuxPlayer.<init>", "LuxPlayer.volume=", "LuxPlayer.paused", "LuxPlayer.fastSeek", "LuxPlayer.pause"},
        )

    def test_instrumented_references_respect_receiver_scope(self):
        code = """
            use { receiver: LuxPlayer ->
                receiver.play()
                val wrapper = Wrapper()
                wrapper.receiver.volume = 0.5
                useState { receiver: LuxState -> receiver.seeking }
                useState { receiver -> receiver.paused }
                fun inspect(receiver: LuxState): Boolean {
                    return receiver.ended
                }
                if (condition) {
                    val receiver = createUi()
                    receiver.duration
                }
                receiver.pause()
            }
            receiver.ended
        """
        self.assertEqual(
            set(kotlin_coverage.references_in_source(code)),
            {"LuxPlayer.play", "LuxState.seeking", "LuxState.ended", "LuxPlayer.pause"},
        )

    def test_an_unclassified_player_declaration_fails(self):
        header = kotlin_coverage.PLAYER_HEADER.read_text(encoding="utf-8").replace(
            "  void Pause();", "  void Pause();\n  void Rewind();")
        self.assert_report_fails("PLAYER_HEADER", self.write("player.h", header),
                                 "Unclassified Player.*Rewind")

    def test_a_stale_player_classification_fails(self):
        header = kotlin_coverage.PLAYER_HEADER.read_text(encoding="utf-8").replace("  void Pause();\n", "")
        self.assert_report_fails("PLAYER_HEADER", self.write("player.h", header), "Stale Player.*Pause")

    def test_a_member_missing_from_the_kotlin_baseline_fails(self):
        api = kotlin_coverage.KOTLIN_API.read_text(encoding="utf-8").replace(" fun setVolume ", " fun renamed ")
        self.assert_report_fails("KOTLIN_API", self.write("lux-core.api", api),
                                 r"Player bindings name missing Kotlin API: LuxPlayer\.volume=$")

    def test_an_event_without_a_kotlin_class_fails(self):
        api = kotlin_coverage.KOTLIN_API.read_text(encoding="utf-8").replace(
            "class cat/lux/LuxEndedEvent ", "class cat/lux/LuxFinishedEvent ")
        self.assert_report_fails("KOTLIN_API", self.write("lux-core.api", api),
                                 "Events without a Kotlin class: EndedEvent")

    def test_an_unclassified_public_type_fails(self):
        for header in kotlin_coverage.PLAYER_INCLUDE.glob("*.h"):
            self.write(header.name, header.read_text(encoding="utf-8"))
        self.write("chapters.h", "struct Chapter {\n  double start = 0.0;\n};\n")
        self.assert_report_fails("PLAYER_INCLUDE", self.directory, "Unclassified public type.*Chapter")

    def test_an_unbound_c_function_fails(self):
        header = kotlin_coverage.C_API_HEADER.read_text(encoding="utf-8")
        header += "\nlux_status lux_player_rewind(lux_handle player);\n"
        self.assert_report_fails("C_API_HEADER", self.write("c_api.h", header),
                                 "neither bound by JNI nor excluded: lux_player_rewind")

    def test_a_function_named_only_in_a_message_is_not_bound(self):
        self.write("bindings.cc", 'Report("lux_player_play \\" lux_player_pause");\nlux_player_load(player);\n')
        self.assertEqual(kotlin_coverage.jni_identifiers(self.directory), {"lux_player_load"})

    def test_an_exclusion_for_a_bound_function_fails(self):
        exclusions = dict(kotlin_coverage.C_API_EXCLUSIONS, lux_player_play="Not bound.")
        self.assert_report_fails("C_API_EXCLUSIONS", exclusions, "Stale C ABI exclusions: lux_player_play")

    def test_surfaces_distinguish_getters_setters_and_functions(self):
        api = self.write("lux-core.api", "\n".join([
            "public final class cat/lux/core/LuxSample {",
            "\tpublic fun <init> ()V",
            "\tpublic final fun getVolume ()D",
            "\tpublic final fun isAtLiveEdge ()Z",
            "\tpublic final fun load ()V",
            "}",
            "",
        ]))
        classes = kotlin_coverage.kotlin_api(api)
        for surface in ("LuxSample", "LuxSample.<init>", "LuxSample.volume",
                        "LuxSample.isAtLiveEdge", "LuxSample.load"):
            self.assertTrue(kotlin_coverage.is_reachable(surface, classes), surface)
        for surface in ("LuxSample.volume=", "LuxSample.pause", "LuxOther", "LuxOther.load"):
            self.assertFalse(kotlin_coverage.is_reachable(surface, classes), surface)


if __name__ == "__main__":
    unittest.main()
