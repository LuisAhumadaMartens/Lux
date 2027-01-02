import copy
import contextlib
import io
import json
import pathlib
import re
import unittest
from unittest import mock

import abi
import generate


ROOT = pathlib.Path(__file__).resolve().parents[2]


class AbiGeneratorTest(unittest.TestCase):
    def setUp(self):
        self.source = abi.load(ROOT / abi.SCHEMA)
        self.outputs = abi.render(self.source)

    def test_committed_abi_outputs_are_current(self):
        self.assertEqual(generate.main(["--check", "--profile", "abi"]), 0)

    def test_swift_ui_sections_follow_the_c_abi(self):
        header = (ROOT / "umbra/c_api/include/umbra/c_api/abi.h").read_text(encoding="utf-8")
        native = sorted(
            (int(value), name)
            for name, value in re.findall(r"#define LUX_UI_SECTION_([A-Z_]+) (\d+)\n", header)
            if name != "COUNT"
        )
        swift = (
            ROOT / "tools/apple/swiftpm-consumer/Sources/LuxPlayerUI/LuxUI.swift"
        ).read_text(encoding="utf-8")
        body = re.search(r"public enum LuxUISection:[^{]*\{([^}]*)\}", swift).group(1)
        cases = [
            re.sub(r"([A-Z])", r"_\1", case).upper()
            for case in re.findall(r"case (\w+)", body)
        ]
        self.assertEqual(cases, [name for _, name in native])

    def test_check_rejects_a_stale_generated_language_output(self):
        rendered = dict(self.outputs)
        path = abi.OUTPUTS["typescript"]
        rendered[path] += "\n"
        with mock.patch.object(abi, "render_from_path", return_value=rendered):
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(
                    generate.main(["--check", "--profile", "abi"]), 1)

    def test_rendering_is_deterministic_for_all_languages(self):
        self.assertEqual(self.outputs, abi.render(copy.deepcopy(self.source)))
        self.assertEqual(set(self.outputs), set(abi.OUTPUTS.values()))

    def test_generated_c_constants_preserve_the_public_abi(self):
        expected = {
            "LUX_STATUS_OK": "((lux_status)0)",
            "LUX_STATUS_INVALID_ARGUMENT": "((lux_status)1)",
            "LUX_STATUS_INVALID_HANDLE": "((lux_status)2)",
            "LUX_STATUS_UNSUPPORTED": "((lux_status)3)",
            "LUX_STATUS_BUFFER_TOO_SMALL": "((lux_status)4)",
            "LUX_STATUS_WRONG_THREAD": "((lux_status)5)",
        }
        groups = [
            ("LUX_EVENT_", (
                "LOADSTART PROGRESS SUSPEND ABORT ERROR EMPTIED STALLED "
                "LOADEDMETADATA LOADEDDATA CANPLAY CANPLAYTHROUGH PLAYING "
                "WAITING SEEKING SEEKED ENDED DURATIONCHANGE TIMEUPDATE PLAY "
                "PAUSE RATECHANGE RESIZE VOLUMECHANGE WARNING LIVEEDGECHANGE "
                "AUDIOTRACKADD AUDIOTRACKREMOVE AUDIOTRACKSCHANGE "
                "VIDEOTRACKADD VIDEOTRACKREMOVE VIDEOTRACKSCHANGE "
                "TEXTTRACKADD TEXTTRACKREMOVE TEXTTRACKSCHANGE "
                "KEYSTATUSCHANGE DRMSESSIONUPDATE")),
            ("LUX_AUDIO_TRACK_", (
                "MAIN ALTERNATIVE DESCRIPTIONS COMMENTARY DUB SIGN EMERGENCY "
                "CAPTIONS SUBTITLES METADATA")),
            ("LUX_VIDEO_TRACK_", (
                "MAIN ALTERNATIVE DESCRIPTIONS COMMENTARY EMERGENCY CAPTIONS "
                "SUBTITLES SIGN METADATA")),
            ("LUX_ASS_CUE_PLACEMENT_", "NOT_ASS ALIGNED POSITIONED"),
            ("LUX_TEXT_EMPHASIS_STYLE_", "NONE AUTO FILLED OPEN"),
            ("LUX_TEXT_EMPHASIS_SYMBOL_", "CIRCLE DOT SESAME"),
            ("LUX_TEXT_EMPHASIS_POSITION_", "OUTSIDE BEFORE AFTER"),
            ("LUX_TEXT_TRACK_",
             "SUBTITLES CAPTIONS DESCRIPTIONS CHAPTERS METADATA"),
            ("LUX_TEXT_TRACK_", "DISABLED HIDDEN SHOWING"),
            ("LUX_PRELOAD_", "NONE METADATA AUTO"),
            ("LUX_CAN_PLAY_TYPE_", "NONE MAYBE PROBABLY"),
            ("LUX_TIME_RANGES_", "BUFFERED SEEKABLE"),
            ("LUX_STATISTIC_", (
                "AVERAGE_INITIAL_STARTUP_TIME STARTUP_FAILURES "
                "PLAYBACK_FAILURE_PERCENTAGE AVERAGE_PLAYBACK_STALLED_COUNT "
                "AVERAGE_STALLED_TIME_PERCENTAGE AVERAGE_PLAYBACK_BITRATE "
                "AVERAGE_SEGMENT_BITRATE RENDITION_SWITCH_COUNT DROPPED_FRAMES "
                "LIVE_LATENCY DISPLAY_WIDTH DISPLAY_HEIGHT OVERLOAD_HEIGHT "
                "RENDITION_CAP_HEIGHT RENDITION_CAP_REASON PLAYBACK_PATH "
                "PLAYBACK_PATH_REASON AUDIO_UNDERRUNS")),
            ("LUX_RENDITION_CAP_REASON_", "DISPLAY DECODE SETTING"),
            ("LUX_PLAYBACK_PATH_", "PIPELINE URL_PLAYER"),
            ("LUX_PLAYBACK_PATH_REASON_",
             "DEFAULT REQUESTED EXTERNAL_PLAYBACK INTERSTITIALS "
             "NO_URL_PLAYER UNSUPPORTED_SOURCE"),
            ("LUX_UI_LAYOUT_", "DESKTOP MOBILE TV"),
            ("LUX_UI_SECTION_",
             "CONTROLS MENU SEEK_BAR FOCUS ANNOUNCEMENTS MODES "
             "THEME_PALETTE THEME_TOKENS THEME_ICONS "
             "THEME_ANIMATIONS THEME_SURFACES LAYOUT PROGRESS SIZE THEME_FONTS ANIMATION"),
            ("LUX_UI_SCHEME_", "DARK LIGHT"),
            ("LUX_UI_CONTRAST_", "STANDARD HIGH"),
            ("LUX_UI_DENSITY_", "DESKTOP PHONE TABLET TV"),
            ("LUX_UI_MOTION_", "FULL REDUCED"),
            ("LUX_UI_DYNAMIC_RANGE_", "SDR HDR"),
            ("LUX_UI_GAMUT_", "SRGB DISPLAY_P3 REC2020"),
            ("LUX_UI_PRESENTATION_", "INLINE FULLSCREEN PICTURE_IN_PICTURE"),
            ("LUX_UI_DIRECTION_", "UP DOWN LEFT RIGHT"),
            ("LUX_UI_SLOT_", "PROGRESS LEADING TRAILING"),
            ("LUX_UI_TRISTATE_", "OFF ON UNCHANGED"),
            ("LUX_UI_EFFECT_", (
                "REQUEST_PRESENTATION BACK_TO_APP CUSTOM_ACTION MENU_CHOICE "
                "SKIP_AD SET_CAPTION_MIRRORING AD_CLICK_THROUGH AD_PAUSE AD_RESUME "
                "PLAY_NEXT PLUGIN_CHOICE")),
            ("LUX_UI_INTENT_", (
                "TOGGLE_PLAY PLAY PAUSE SEEK_STEPS SEEK_TO_FRACTION "
                "SCRUB_BEGIN SCRUB_MOVE SCRUB_END SCRUB_CANCEL SET_VOLUME "
                "VOLUME_STEPS TOGGLE_MUTE TOGGLE_FULLSCREEN SHOW_CONTROLS "
                "HIDE_CONTROLS TOGGLE_CONTROLS POINTER_ACTIVITY "
                "POINTER_ENTERED POINTER_LEFT NAVIGATE BACK ACTIVATE_FOCUSED "
                "ACTIVATE FOCUS_CONTROL FOCUS_TRAVERSE FOCUS_CHROME "
                "MOVE_FOCUS OPEN_MENU MENU_NAVIGATE MENU_BACK MENU_ACTIVATE "
                "MENU_PICK SKIP_AD ACTIVATE_CUSTOM PASS_BACK ENTER_PIP "
                "EXIT_PIP TOGGLE_PIP CANCEL_PIP APP_BACKGROUNDED "
                "APP_FOREGROUNDED TOGGLE_CAPTIONS SEEK_TO_LIVE "
                "AD_CLICK_THROUGH POINTER_TRACK_DISTANCE CYCLE_TIME_MODE "
                "USE_INPUT DISMISS_NOTICE PLAY_NEXT CANCEL_UP_NEXT REPORT_UP_NEXT "
                "STATISTICS_HOLD_BEGIN STATISTICS_HOLD_MOVE STATISTICS_HOLD_END STATISTICS_HOLD_CANCEL STATISTICS_SHOW_CODE STATISTICS_ENTER_CODE STATISTICS_CLOSE REPORT_AD_VOLUME TOGGLE_ERROR_DETAILS "
                "POINTER_LEFT_PLAYER POINTER_ENTERED_PLAYER SET_PICTURE_RANGE")),
            ("LUX_UI_PICTURE_RANGE_", "AUTO HDR SDR"),
            ("LUX_UI_AD_EVENT_", (
                "BREAK_START AD_START PROGRESS SKIPPABLE_STATE_CHANGE PAUSE "
                "RESUME BREAK_END")),
        ]
        for prefix, names in groups:
            expected.update({prefix + name: str(index)
                             for index, name in enumerate(names.split())})
        for prefix, names in (
                ("LUX_VIDEO_CODEC_", "UNKNOWN H264 HEVC AV1 VP9 VP8 THEORA"),
                ("LUX_VIDEO_RANGE_", "SDR PQ HLG DOLBY_VISION")):
            expected.update({prefix + name: str(index)
                             for index, name in enumerate(names.split())})
        flag_groups = [
            ("LUX_STYLED_CUE_", (
                "SNAP_TO_LINES LINE_AUTO VERTICAL SIZE_IS_REGION_EXTENT "
                "RIGHT_TO_LEFT CONSTRAIN_SIZE_TO_ANCHOR ASSIGN_ID "
                "VERTICAL_GROWING_RIGHT")),
            ("LUX_STYLED_RUN_", (
                "HAS_TIMESTAMP BOLD ITALIC UNDERLINE HAS_FOREGROUND_COLOR "
                "HAS_BACKGROUND_COLOR HAS_EMPHASIS_COLOR")),
            ("LUX_BITMAP_CUE_", "HAS_REGION ASSIGN_ID"),
            ("LUX_UI_AD_FLAG_",
             "SKIPPABLE PROVIDER_RENDERS_UI PROVIDER_OWNS_SKIP CLICK_THROUGH"),
            ("LUX_THEME_REGISTRATION_",
             "ALLOW_DOWNGRADE ALLOW_PUBLISHER_CHANGE"),
        ]
        for prefix, names in flag_groups:
            expected.update({prefix + name: str(1 << index)
                             for index, name in enumerate(names.split())})
        c_header = self.outputs[abi.OUTPUTS["c"]]
        actual = {
            line.split()[1]: " ".join(line.split()[2:])
            for line in c_header.splitlines() if line.startswith("#define LUX_")
        }
        self.assertEqual(actual, expected)

    def test_event_layout_and_typed_payloads_are_preserved(self):
        c_header = self.outputs[abi.OUTPUTS["c"]]
        self.assertIn(
            "typedef struct lux_event {\n"
            "  uint32_t struct_size;\n"
            "  uint32_t type;\n"
            "  uint64_t sequence;\n"
            "  double current_time;\n"
            "  double duration;\n"
            "  uint32_t error_code;\n"
            "} lux_event;",
            c_header)
        typescript = self.outputs[abi.OUTPUTS["typescript"]]
        kotlin = self.outputs[abi.OUTPUTS["kotlin"]]
        swift = self.outputs[abi.OUTPUTS["swift"]]
        for content in (typescript, kotlin, swift):
            self.assertIn("LuxEventType", content)
            self.assertIn("currentTime", content)
            self.assertIn("duration", content)
            self.assertNotIn("ErrorCode", content)
            self.assertNotIn("//", content)
            self.assertNotIn("/*", content)
        self.assertIn("readonly sequence: bigint;", typescript)
        self.assertIn("readonly errorCode: number;", typescript)
        self.assertIn("override val sequence: ULong", kotlin)
        self.assertIn("override val errorCode: UInt", kotlin)
        self.assertIn("val errorCode: UInt?", kotlin)
        self.assertIn("data class LuxErrorEvent(", kotlin)
        self.assertIn("data class LuxPlayEvent(", kotlin)
        self.assertIn("data class LuxWarningEvent(", kotlin)
        self.assertNotIn("data class Error(", kotlin)
        self.assertNotIn("data class Play(", kotlin)
        self.assertNotIn("data class Warning(", kotlin)
        self.assertIn("sequence: UInt64", swift)
        self.assertIn("errorCode: UInt32", swift)

    def test_kotlin_error_property_uses_schema_name(self):
        source = copy.deepcopy(self.source)
        field = next(field for field in source["event_struct"]["fields"]
                     if field["name"] == "error_code")
        field["kotlin_name"] = "failureCode"
        with mock.patch.object(abi.tomllib, "load", return_value=source):
            source = abi.load(ROOT / abi.SCHEMA)
        kotlin = abi.render(source)[abi.OUTPUTS["kotlin"]]
        self.assertIn("  public val failureCode: UInt?", kotlin)
        self.assertIn("override val failureCode: UInt", kotlin)
        self.assertNotIn("errorCode", kotlin)

    def test_c_api_includes_generated_declarations_without_replacing_other_types(self):
        header = (ROOT / "umbra/c_api/include/umbra/c_api/c_api.h").read_text(
            encoding="utf-8")
        self.assertIn('#include "abi.h"', header)
        self.assertIn('#include "error_codes.h"', header)
        self.assertNotIn("#define LUX_STATUS_", header)
        self.assertNotIn("#define LUX_EVENT_", header)
        self.assertIn("typedef struct lux_statistics {", header)
        self.assertIn("lux_status lux_player_poll_event", header)

    def test_source_validation_rejects_drifted_or_incomplete_contracts(self):
        changes = []

        invalid = copy.deepcopy(self.source)
        invalid["enums"][1]["values"][0]["value"] = 1
        changes.append(invalid)

        invalid = copy.deepcopy(self.source)
        invalid["event_struct"]["fields"].reverse()
        changes.append(invalid)

        invalid = copy.deepcopy(self.source)
        invalid["events"].pop()
        changes.append(invalid)

        invalid = copy.deepcopy(self.source)
        invalid["events"][4]["payload_fields"].remove("error_code")
        changes.append(invalid)

        for index, source in enumerate(changes):
            with self.subTest(case=index):
                with mock.patch.object(abi.tomllib, "load",
                                       return_value=source):
                    with self.assertRaises(abi.AbiError):
                        abi.load(ROOT / abi.SCHEMA)

    def test_missing_event_field_name_reports_schema_error(self):
        source = copy.deepcopy(self.source)
        source["event_struct"]["fields"][0].pop("name")
        with mock.patch.object(abi.tomllib, "load", return_value=source):
            with self.assertRaisesRegex(abi.AbiError, "missing name"):
                abi.load(ROOT / abi.SCHEMA)

    def test_events_without_a_summary_or_with_a_broken_cell_are_rejected(self):
        cases = {
            "missing summary": lambda source: source["events"][0].pop(
                "summary"),
            "unfinished summary": lambda source: source["events"][0].update(
                summary="The player starts loading"),
            "pipe in summary": lambda source: source["events"][0].update(
                summary="Loads | plays."),
            "empty detail": lambda source: source["events"][0].update(
                detail=" "),
            "unknown key": lambda source: source["events"][0].update(
                note="Extra."),
            "missing field summary": lambda source: (
                source["event_struct"]["fields"][2].pop("summary")),
        }
        for name, change in cases.items():
            with self.subTest(case=name):
                source = copy.deepcopy(self.source)
                change(source)
                with mock.patch.object(abi.tomllib, "load",
                                       return_value=source):
                    with self.assertRaises(abi.AbiError):
                        abi.load(ROOT / abi.SCHEMA)

    def test_reference_lists_every_event_once_with_its_constant(self):
        reference = self.outputs[abi.OUTPUTS["reference"]]
        rows = [line for line in reference.splitlines()
                if line.startswith("| `") and "LUX_EVENT_" in line]
        values = next(enum for enum in self.source["enums"]
                      if enum["name"] == "LuxEventType")["values"]
        self.assertEqual(len(rows), len(values))
        for value, row in zip(values, rows):
            with self.subTest(event=value["name"]):
                self.assertIn(
                    f"`LUX_EVENT_{value['c_name']}` ({value['value']})", row)
                self.assertEqual(row.count("|"), 7)

    def test_reference_uses_the_names_the_web_player_dispatches(self):
        reference = self.outputs[abi.OUTPUTS["reference"]]
        names = [line.split("`")[1] for line in reference.splitlines()
                 if line.startswith("| `") and "LUX_EVENT_" in line]
        bindings = json.loads(
            (ROOT / "web/bindings.json").read_text(encoding="utf-8"))
        self.assertEqual(names, bindings["events"][:len(names)])
        self.assertEqual(bindings["events"][len(names):],
                         ["outputcommitted", "decodingprobeschange"])

    def test_reference_shows_the_detail_only_where_an_event_has_one(self):
        source = copy.deepcopy(self.source)
        source["events"][0]["detail"] = "A test detail."
        reference = abi.render(source)[abi.OUTPUTS["reference"]]
        rows = {line.split("`")[1]: line for line in reference.splitlines()
                if line.startswith("| `") and "LUX_EVENT_" in line}
        self.assertTrue(rows["loadstart"].endswith("| A test detail. |"))
        self.assertTrue(rows["progress"].endswith("| None |"))


if __name__ == "__main__":
    unittest.main()
