import contextlib
import copy
import io
import pathlib
import tempfile
import unittest

import check_theme_contract as check
import token_model
from json_schema import Validator

ROOT = pathlib.Path(__file__).resolve().parents[2]
CONTRACT = check.load_json(ROOT / "design/contract/contract.json")
SCHEMA = check.load_json(ROOT / "design/contract/theme.schema.json")
FIXTURES = check.load_fixtures(ROOT)
CASES = check.load_json(ROOT / check.CASES)
VALIDATOR = Validator(SCHEMA)
ANIMATIONS = CONTRACT["animations"]


def problems(fixture, *edits):
    manifest = copy.deepcopy(FIXTURES[fixture])
    for edit in edits:
        check.apply_edit(manifest, list(edit))
    return check.manifest_errors(manifest, VALIDATOR, ANIMATIONS)


def disagreements(mutate_contract=None, mutate_schema=None):
    contract = copy.deepcopy(CONTRACT)
    schema = copy.deepcopy(SCHEMA)
    if mutate_contract:
        mutate_contract(contract)
    if mutate_schema:
        mutate_schema(schema)
    return check.agreement_errors(contract, schema)


class RepositoryTest(unittest.TestCase):
    def test_every_file_agrees(self):
        self.assertEqual(check.run(ROOT), [])

    def test_main_reports_success_and_failure(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(check.main(["--root", str(ROOT)]), 0)
        self.assertIn("agree", out.getvalue())

    def test_the_three_example_manifests_are_the_fixtures(self):
        self.assertEqual(sorted(FIXTURES), ["harbour", "slate", "thread"])
        for name in FIXTURES:
            self.assertEqual(problems(name), [], name)

    def test_the_corpus_has_valid_and_invalid_cases_with_unique_names(self):
        names = [case["name"] for case in CASES]
        self.assertEqual(len(names), len(set(names)))
        self.assertGreaterEqual(len(names), 47)
        self.assertTrue(any(case["expect"] == "valid" for case in CASES))
        self.assertTrue(any(case["expect"] == "invalid" for case in CASES))
        self.assertEqual(check.case_errors(CASES, FIXTURES, VALIDATOR, ANIMATIONS), [])

    def test_the_schema_and_contract_share_one_version(self):
        self.assertEqual(CONTRACT["contract"], 3)
        self.assertEqual(CONTRACT["format"], 1)
        self.assertTrue(SCHEMA["$id"].endswith(f"/theme/{CONTRACT['format']}/theme.schema.json"))


class AcceptanceTest(unittest.TestCase):
    def test_control_spacing_settings(self):
        self.assertEqual(problems(
            "slate",
            ("set", "/settings/ui.controls.spacing.gap_px", 22),
            ("set", "/settings/ui.controls.spacing.side_px", 36),
            ("set", "/settings/ui.controls.shadows", True),
            ("set", "/settings/ui.time.separator", "dot"),
            ("set", "/settings/ui.controls.centre_play", "glass"),
            ("set", "/settings/ui.controls.glass", "awake"),
            ("set", "/settings/ui.controls.auto_hide_touch_ms", 3000),
            ("set", "/settings/ui.controls.auto_hide_tv_ms", 4000),
            ("set", "/settings/ui.progress.ad_marks", "dot"),
            ("set", "/settings/ui.spinner.size_px", 56),
        ), [])
        for key, value in {
            "ui.controls.spacing.gap_px": -1,
            "ui.controls.spacing.bottom_px": 257,
            "ui.controls.spacing.captions_px": 257,
            "ui.controls.shadows": "yes",
            "ui.time.separator": "/",
            "ui.controls.centre_play": "square",
            "ui.controls.glass": True,
            "ui.controls.auto_hide_touch_ms": -1,
            "ui.controls.auto_hide_tv_ms": "slow",
            "ui.progress.ad_marks": "line",
            "ui.spinner.size_px": 257,
        }.items():
            with self.subTest(key=key):
                self.assertTrue(problems("slate", ("set", "/settings/" + key, value)))

    def test_progress_and_bottom_shade_settings(self):
        self.assertEqual(problems(
            "slate",
            ("set", "/settings/ui.progress.rest_height_px", 4),
            ("set", "/settings/ui.progress.awake_height_px", 8),
            ("set", "/settings/ui.progress.rest_opacity", 0),
            ("set", "/settings/ui.progress.near_opacity", 0.2),
            ("set", "/settings/ui.progress.show_buffered", False),
            ("set", "/settings/ui.surface.bottom_shade.height", 0.42),
            ("set", "/settings/ui.surface.bottom_shade.smallest_height", 0.60),
            ("set", "/settings/ui.surface.bottom_shade.rest_strength", 0.85),
            ("set", "/settings/ui.surface.bottom_shade.near_strength", 1),
        ), [])
        for key, value in {
            "ui.progress.rest_height_px": 4.5,
            "ui.progress.awake_height_px": 65,
            "ui.progress.near_opacity": -0.01,
            "ui.progress.show_buffered": 1,
            "ui.surface.bottom_shade.height": 1.01,
            "ui.surface.bottom_shade.smallest_height": -0.01,
            "ui.surface.bottom_shade.rest_strength": "0.85",
        }.items():
            with self.subTest(key=key):
                path = "/settings/" + key
                self.assertTrue(problems("slate", ("set", path, value)))

    def test_unknown_animation_target_is_rejected_in_both_motion_modes(self):
        targets = {
            "/animations/controls.show/tracks/0/target": "halo",
            "/animations/controls.show/reduced/tracks/0/target": "halo.part",
        }
        for path, target in targets.items():
            with self.subTest(path=path):
                self.assertIn(
                    f"{path}: animation target {target!r} has unknown contract target 'halo'",
                    problems("slate", ("set", path, target)))

    def test_known_target_base_is_accepted_with_a_dotted_suffix(self):
        path = "/animations/controls.show/tracks/0/target"
        self.assertEqual(problems("slate", ("set", path, "region.test_part")), [])

    def test_settings_menu_styles_and_slots(self):
        version_two = ("set", "/requires/contract", 2)
        for style in CONTRACT["settingsMenu"]["styles"]:
            with self.subTest(style=style):
                edit = ("set", "/settingsMenu", style)
                self.assertTrue(problems("slate", edit))
                self.assertFalse(problems("slate", edit, version_two))
        self.assertTrue(problems("slate", ("set", "/settingsMenu", "grid"), version_two))
        self.assertTrue(problems("slate", ("set", "/settingsMenu", True), version_two))
        for slot, target in (("open", "menu.categories"), ("page", "menu.page"),
                             ("choice", "menu.selection"), ("close", "menu")):
            with self.subTest(slot=slot):
                path = f"/animations/menu.{slot}"
                track = {"target": target, "property": "opacity", "keyframes": [
                    {"at": 0, "value": 1 if slot == "close" else 0},
                    {"at": 1, "value": 0 if slot == "close" else 1},
                ]}
                animation = {"duration_ms": 110, "tracks": [track]}
                self.assertTrue(problems("slate", ("set", path, animation)))
                self.assertFalse(problems("slate", ("set", path, animation), version_two))
                self.assertTrue(problems("slate", ("set", path, animation), version_two,
                                         ("set", f"{path}/tracks/0/target", "menu.quality")))
                self.assertTrue(problems("slate", ("set", path, animation), version_two,
                                         ("set", f"{path}/tracks/0/target", "icon")))
                rest = 0 if slot == "close" else 1
                self.assertTrue(problems("slate", ("set", path, animation), version_two,
                                         ("set", f"{path}/tracks/0/keyframes/{rest}/value", 0)))
                vector_track = {**track, "property": "trim", "keyframes": [
                    {"at": 0, "value": [0, 0]}, {"at": 1, "value": [0, 1]},
                ]}
                self.assertTrue(problems("slate", ("set", path, {**animation, "tracks": [vector_track]}),
                                         version_two))
                self.assertTrue(problems("slate", ("set", path, {
                    **animation, "reduced": animation}), version_two))

    def test_icons_need_the_contract_that_introduced_them(self):
        for name, version in CONTRACT["icons"]["introduced"].items():
            with self.subTest(name=name):
                edit = ("set", f"/icons/{name}", "icons/play.svg")
                self.assertTrue(problems("slate", edit, ("set", "/requires/contract", version - 1)))
                self.assertFalse(problems("slate", edit, ("set", "/requires/contract", version)))

    def test_strict_schema_rejects_bad_contract_two_slots_by_path(self):
        cases = {
            **{f"/icons/{name}": False for name, version in CONTRACT["icons"]["introduced"].items()
               if version == 2},
            "/settings/ui.controls.skip_feedback": "seconds",
            "/statistics/surface": "glassless",
            "/detailed": 0,
            "/reconnecting": "drawer",
        }
        for path, value in cases.items():
            with self.subTest(path=path):
                edits = [("set", "/requires/contract", 2)]
                if path.startswith("/statistics/"):
                    edits.append(("set", "/statistics", {}))
                self.assertTrue(any(message.startswith(f"{path}:")
                                    for message in problems("slate", *edits, ("set", path, value))))

    def test_reconnecting_uses_contract_two(self):
        for style in CONTRACT["reconnecting"]["styles"]:
            with self.subTest(style=style):
                edit = ("set", "/reconnecting", style)
                self.assertTrue(problems("slate", edit))
                self.assertFalse(problems("slate", edit, ("set", "/requires/contract", 2)))

    def test_identity_members(self):
        self.assertTrue(problems("thread", ("remove", "/id")))
        self.assertTrue(problems("thread", ("set", "/version", "1.0")))
        self.assertTrue(problems("thread", ("set", "/version", "1.0.0+build.1")))
        self.assertTrue(problems("thread", ("set", "/version", "1.00.0")))
        self.assertFalse(problems("thread", ("set", "/version", "1.0.0-rc.1")))

    def test_layout_defaults_must_cover_and_belong(self):
        self.assertTrue(problems("harbour", ("remove", "/layoutDefaults/tv")))
        self.assertTrue(problems("slate", ("set", "/layoutDefaults/foldable", "two_row")))
        self.assertTrue(problems("harbour", ("set", "/layoutDefaults/tv", "nowhere")))
        self.assertTrue(problems("harbour", ("set", "/layoutDefaults/tv", "hybrid")))
        self.assertFalse(problems("harbour"))

    def test_layout_default_messages_name_the_class(self):
        messages = problems("harbour", ("remove", "/layoutDefaults/tv"))
        self.assertTrue(any("class tv" in message for message in messages))

    def test_aspect_ratio_fit_and_sizing(self):
        for good in ("1:1", "10000:10000", "16:9"):
            self.assertFalse(problems("thread", ("set", "/aspectRatio", good)), good)
        for bad in ("0:9", "16:0", "10001:9", "16/9", "16:9:1", ""):
            self.assertTrue(problems("thread", ("set", "/aspectRatio", bad)), bad)
        for good in ("contain", "cover", "stretch"):
            self.assertFalse(problems("harbour", ("set", "/fit", good)), good)
        self.assertTrue(problems("harbour", ("set", "/fit", "fill")))
        for good in ("fixed", "dynamic"):
            self.assertFalse(problems("thread", ("set", "/sizing", good)), good)
        self.assertTrue(problems("thread", ("set", "/sizing", "auto")))

    def test_route_controls_are_not_assets_and_accept_only_two_keys(self):
        self.assertTrue(problems("slate", ("set", "/icons/airplay", "icons/airplay.svg")))
        self.assertTrue(problems("slate", ("set", "/icons/cast", "icons/cast.svg")))
        self.assertTrue(problems("harbour", ("set", "/decorations/cast", "decorations/cast.svg")))
        self.assertTrue(problems(
            "harbour", ("set", "/animations/fullscreenToggle/tracks/0/keyframes/1/value", "airplay")))
        self.assertTrue(problems(
            "harbour", ("set", "/animations/seek/tracks/1/keyframes/0/value", "cast")))
        self.assertTrue(problems("slate", ("set", "/routeControls/pip", {})))
        self.assertFalse(problems("slate", ("set", "/routeControls/cast", {})))

    def test_the_three_named_members_cannot_be_repeated_in_settings(self):
        self.assertTrue(problems("harbour", ("set", "/settings/ui.video.fit", "cover")))
        self.assertTrue(problems("thread", ("set", "/settings/ui.size.mode", "fixed")))
        self.assertTrue(problems("thread", ("set", "/settings/ui.size.aspect_ratio", "16:9")))
        self.assertFalse(problems(
            "harbour", ("set", "/options/dock/settings/bare/ui.video.fit", "cover")))

    def test_settings_are_limited_to_themeable_keys_and_required_keys_are_present(self):
        self.assertTrue(problems("thread", ("set", "/settings/network.retry.max_attempts", 3)))
        self.assertTrue(problems("thread", ("set", "/settings/ui.theme.signature", "required")))
        self.assertTrue(problems("thread", ("remove", "/settings/ui.time.mode")))
        self.assertFalse(problems("thread", ("remove", "/settings/ui.controls.idle")))

    def test_television_variants_need_contract_three_and_cannot_nest(self):
        tv = {"duration_ms": 360, "tracks": [{
            "target": "region.bottom", "property": "translate",
            "bottom_height": {"extra_px": 45},
            "keyframes": [{"at": 0, "value": [0, 1]}, {"at": 1, "value": [0, 0]}],
        }]}
        edit = ("set", "/animations", {"controls.show": {
            "duration_ms": 250, "tracks": tv["tracks"], "tv": tv,
        }})
        contract = ("set", "/requires/contract", 3)
        self.assertTrue(problems("thread", edit))
        self.assertFalse(problems("thread", edit, contract))
        self.assertTrue(problems("thread", edit, contract,
                                 ("set", "/animations/controls.show/tv/tv", tv)))
        self.assertTrue(problems("thread", edit, contract,
                                 ("set", "/animations/controls.show/tv/tracks/0/target", "items")))

    def test_card_styles_are_optional_and_require_contract_three(self):
        version_three = ("set", "/requires/contract", 3)
        styles = ("set", "/cardStyles", {"error": "sheet", "notice": "list"})
        self.assertEqual(problems("thread", version_three, styles), [])
        self.assertTrue(problems("thread", ("set", "/requires/contract", 2), styles))
        for card in ("error", "notice"):
            for value in ("glass", 2):
                with self.subTest(card=card, value=value):
                    self.assertTrue(problems(
                        "thread", version_three, ("set", "/cardStyles", {card: value})))
        self.assertTrue(problems(
            "thread", version_three, ("set", "/cardStyles", {"unknown": "panel"})))

    def test_a_newer_contract_is_refused(self):
        self.assertTrue(problems("thread", ("set", "/requires/contract", 4)))
        self.assertFalse(problems("thread", ("set", "/requires/contract", 3)))
        self.assertFalse(problems("thread", ("set", "/requires/contract", 2)))
        self.assertFalse(problems("thread", ("set", "/requires/contract", 1)))

    def test_ambient_filter_selection_checks_the_stack(self):
        self.assertFalse(problems("harbour"))
        self.assertTrue(problems("harbour", ("set", "/settings/ui.video.fill.filter", "frost")))
        self.assertTrue(problems("harbour", ("set", "/settings/ui.video.fill.filter", "none")))
        self.assertTrue(problems(
            "harbour", ("set", "/options/dock/settings/bare/ui.video.fill.filter", "frost")))

    def test_harbours_glass_stacks_pass_for_glass_and_fail_for_ambient_fill(self):
        for stack in ("frost", "frost_refracted"):
            with self.subTest(stack=stack):
                self.assertFalse(problems("harbour", ("set", "/surfaces/dock/filter", stack)))
                self.assertTrue(problems("harbour", ("set", "/settings/ui.video.fill.filter", stack)))

    def test_ambient_filter_selection_requires_a_string(self):
        for path in ("/settings/ui.video.fill.filter", "/options/dock/settings/bare/ui.video.fill.filter"):
            self.assertFalse(problems("harbour", ("set", path, "")))
            for value in (False, 0, [], ["frost"]):
                with self.subTest(path=path, value=value):
                    self.assertTrue(problems("harbour", ("set", path, value)))

    def test_fill_mode_and_colour_have_the_declared_types(self):
        for path in ("/settings", "/options/dock/settings/bare"):
            self.assertTrue(problems("harbour", ("set", f"{path}/ui.video.fill.mode", "noise")))
            self.assertTrue(problems("harbour", ("set", f"{path}/ui.video.fill.color", 42)))

    def test_cross_reference_checks_require_a_structurally_valid_manifest(self):
        for path, value in (("/settings", False), ("/layoutDefaults", []), ("/layouts", None)):
            with self.subTest(path=path):
                self.assertTrue(problems("harbour", ("set", path, value)))


class EditTest(unittest.TestCase):
    def test_set_remove_and_append(self):
        document = {"a": [1, {"b": 2}], "c": {}}
        check.apply_edit(document, ["set", "/a/1/b", 3])
        check.apply_edit(document, ["set", "/a/0", 0])
        check.apply_edit(document, ["append", "/a", 9])
        check.apply_edit(document, ["set", "/c/x.y", True])
        check.apply_edit(document, ["remove", "/a/1"])
        self.assertEqual(document, {"a": [0, 9], "c": {"x.y": True}})

    def test_remove_from_an_object_and_escaped_keys(self):
        document = {"a/b": {"c": 1}}
        check.apply_edit(document, ["remove", "/a~1b/c"])
        self.assertEqual(document, {"a/b": {}})

    def test_edits_copy_their_value(self):
        document = {}
        value = {"k": [1]}
        check.apply_edit(document, ["set", "/v", value])
        value["k"].append(2)
        self.assertEqual(document, {"v": {"k": [1]}})

    def test_unknown_edit_is_refused(self):
        with self.assertRaises(ValueError):
            check.apply_edit({}, ["swap", "/a"])


class CaseRunnerTest(unittest.TestCase):
    def run_cases(self, cases):
        return check.case_errors(cases, FIXTURES, VALIDATOR, ANIMATIONS)

    def test_wrong_expectations_are_reported(self):
        messages = self.run_cases([
            {"name": "x", "fixture": "thread", "edits": [["remove", "/id"]], "expect": "valid"},
            {"name": "y", "fixture": "thread", "edits": [], "expect": "invalid"},
            {"name": "z", "fixture": "thread", "edits": [], "expect": "maybe"},
        ])
        self.assertEqual(len(messages), 3)
        self.assertIn("expected valid", messages[0])
        self.assertIn("expected invalid", messages[1])
        self.assertIn("valid or invalid", messages[2])

    def test_duplicate_names_are_reported(self):
        case = {"name": "x", "fixture": "thread", "edits": [], "expect": "valid"}
        self.assertTrue(any("twice" in message for message in self.run_cases([case, case])))

    def test_fixture_errors_name_the_fixture(self):
        broken = {"thread": {**FIXTURES["thread"], "id": 3}}
        messages = check.fixture_errors(broken, VALIDATOR, ANIMATIONS)
        self.assertTrue(messages)
        self.assertTrue(all(message.startswith("fixture thread:") for message in messages))


class AgreementTest(unittest.TestCase):
    def test_an_untouched_pair_agrees(self):
        self.assertEqual(disagreements(), [])

    def expect(self, text, mutate_contract=None, mutate_schema=None):
        messages = disagreements(mutate_contract, mutate_schema)
        self.assertTrue(
            any(text in message for message in messages), f"{text!r} not in {messages}")

    def test_versions(self):
        self.expect("format", lambda c: c.update(format=2))
        self.expect("requires.contract", lambda c: c.update(contract=4))
        self.expect("schemes", lambda c: c["schemes"].append("sepia"))

    def test_token_context_dimensions_and_values(self):
        self.expect("token contexts", lambda c: c["tokenContexts"].pop("motion"))
        self.expect("token context density", lambda c: c["tokenContexts"]["density"].append("watch"))

    def test_icons_and_routes(self):
        self.expect("icons: only the contract has rewind", lambda c: c["icons"]["replaceable"].append("rewind"))
        self.expect("icons: only the schema has play", lambda c: c["icons"]["replaceable"].remove("play"))
        self.expect("route identifiers", lambda c: c["icons"]["route"].append("miracast"))
        self.expect("routeControls properties", lambda c: c["routeControls"]["properties"].append("shadow"))
        self.expect(
            "routeControls identifier definition",
            mutate_schema=lambda s: s["properties"]["routeControls"]["propertyNames"].update(
                {"$ref": "#/$defs/name"}))
        self.expect("both replaceable and a route", lambda c: c["icons"]["replaceable"].append("cast"))

    def test_controls(self):
        self.expect("controls: only the contract has sleep_timer",
                    lambda c: c["controls"]["placeable"].append("sleep_timer"))
        self.expect("both placeable and unplaceable", lambda c: c["controls"]["unplaceable"].append("mute"))

    def test_layout_vocabulary_and_limits(self):
        self.expect("layout classes", lambda c: c["layout"]["classes"].append("watch"))
        self.expect("slots", lambda c: c["layout"]["slots"].append("middle"))
        self.expect("regions", lambda c: c["layout"]["regions"].remove("edge"))
        self.expect("layout items", lambda c: c["layout"]["items"].append("logo"))
        self.expect("growing items", lambda c: c["layout"]["growingItems"].append("title"))
        self.expect("layouts limit", lambda c: c["layout"]["limits"].update(layouts=13))
        self.expect("rows limit", lambda c: c["layout"]["limits"].update(rows=4))
        self.expect("items per row limit", lambda c: c["layout"]["limits"].update(itemsPerRow=9))
        self.expect("controls per slot limit", lambda c: c["layout"]["limits"].update(controlsPerSlot=33))

    def test_animation_vocabulary_and_limits(self):
        self.expect("animation slots", lambda c: c["animations"]["slots"].pop("scrub"))
        self.expect(
            "animation slot playPause kind",
            lambda c: c["animations"]["slots"]["playPause"].update(kind="loop"))
        self.expect(
            "is not a replaceable icon",
            lambda c: c["animations"]["slots"]["playPause"]["icons"].append("rewind"))
        self.expect(
            "is not a contract target",
            lambda c: c["animations"]["slots"]["scrub"]["targets"].append("sky"))
        self.expect("animation properties", lambda c: c["animations"]["properties"].append("blur"))
        self.expect("reduced animation properties", lambda c: c["animations"]["reducedProperties"].append("scale"))
        for key in ("transitionMs", "delayMs", "loopMinMs", "loopMaxMs", "reducedTransitionMs",
                    "reducedLoopMinMs", "keyframes", "tracks", "staggerMs"):
            self.expect(
                "limit", lambda c, key=key: c["animations"]["limits"].update({key: 7}))

    def test_filters(self):
        self.expect("filter operations", lambda c: c["filters"]["operations"].pop("noise"))
        self.expect(
            "filter noise parameters",
            lambda c: c["filters"]["operations"]["noise"]["parameters"]["amount"].update(maximum=1))
        self.expect(
            "filter tint parameters",
            lambda c: c["filters"]["operations"]["tint"]["parameters"]["color"].update(type="number"))
        self.expect(
            "limited to the first position",
            lambda c: c["filters"]["operations"]["vignette"].update(position="first"))
        self.expect("filter stack limit", lambda c: c["filters"]["limits"].update(operations=9))
        self.expect("effect fallback limit", lambda c: c["filters"]["limits"].update(effectFallbackOperations=4))
        self.expect("effect occupies the whole stack", lambda c: c["filters"]["effect"].update(wholeStack=False))
        self.expect("effect fallback requirement", lambda c: c["filters"]["effect"].update(fallback="optional"))

    def test_settings(self):
        self.expect(
            "themeable settings",
            lambda c: c["settings"]["themeable"].update({"ui.progress.glow": "optional"}))
        self.expect(
            "required settings",
            lambda c: c["settings"]["themeable"].update({"ui.time.toggle": "required"}))
        self.expect(
            "is not a ui setting name",
            lambda c: c["settings"]["themeable"].update({"network.timeout": "optional"}))
        self.expect(
            "unknown level",
            lambda c: c["settings"]["themeable"].update({"ui.time.mode": "always"}))
        self.expect("named member settings", lambda c: c["settings"]["members"].update(fit="ui.fit"))
        self.expect("named members", lambda c: c["settings"]["members"].update(zoom="ui.zoom"))
        self.expect(
            "never themeable",
            lambda c: c["settings"]["neverThemeable"].append("ui.time.mode"))

    def test_swapped_setting_members_are_reported(self):
        def swap_members(contract):
            contract["settings"]["members"].update(fit="ui.size.mode", sizing="ui.video.fit")

        messages = disagreements(swap_members)
        self.assertEqual(len(messages), 2)
        self.assertIn("named member fit setting ui.size.mode reference", messages[0])
        self.assertIn("named member sizing setting ui.video.fit reference", messages[1])

    def test_aspect_ratio_setting_reference_is_checked(self):
        for replacement in ({}, True):
            def replace_schema(schema):
                schema["$defs"]["typedSettings"]["properties"]["ui.size.aspect_ratio"] = replacement

            with self.subTest(replacement=replacement):
                self.expect(
                    "named member aspectRatio setting ui.size.aspect_ratio reference", None, replace_schema)

    def test_the_schema_side_is_checked_too(self):
        def drop_slot(schema):
            del schema["properties"]["animations"]["properties"]["error"]

        self.expect("animation slots: only the contract has error", None, drop_slot)

        def add_icon(schema):
            schema["$defs"]["iconName"]["enum"].append("rewind")

        self.expect("only the schema has rewind", None, add_icon)

        def raise_limit(schema):
            schema["$defs"]["transition"]["properties"]["duration_ms"]["maximum"] = 3000

        self.expect("transition duration", None, raise_limit)

    def test_a_missing_schema_member_is_reported_not_raised(self):
        def drop(schema):
            del schema["$defs"]["iconName"]

        self.expect("the schema lacks the expected member", None, drop)


class TokenAndIconTest(unittest.TestCase):
    catalogue = token_model.load(ROOT / "tools/design/tokens")

    def test_the_contract_lists_every_token_with_its_type(self):
        self.assertEqual(check.token_errors(CONTRACT, self.catalogue), [])
        self.assertIn("color.surface.base", CONTRACT["tokens"]["semantic"])
        self.assertEqual(CONTRACT["tokens"]["semantic"]["color.surface.base"], "color")

    def test_an_added_removed_or_retyped_token_is_reported(self):
        added = copy.deepcopy(CONTRACT)
        added["tokens"]["semantic"]["color.glow"] = "color"
        self.assertTrue(any("color.glow" in m for m in check.token_errors(added, self.catalogue)))
        removed = copy.deepcopy(CONTRACT)
        del removed["tokens"]["component"]["player.button.background"]
        self.assertTrue(any("player.button.background" in m for m in check.token_errors(removed, self.catalogue)))
        retyped = copy.deepcopy(CONTRACT)
        retyped["tokens"]["semantic"]["color.surface.base"] = "dimension"
        self.assertTrue(any("type dimension" in m for m in check.token_errors(retyped, self.catalogue)))

    def test_pairs_require_one_role_and_known_colours(self):
        for edit, expected in [
            (lambda pairs: pairs[0].pop("role"), "one recognised role"),
            (lambda pairs: pairs[0].update(role=["graphic", "text"]), "one recognised role"),
            (lambda pairs: pairs.append({**pairs[0], "role": "exempt"}), "duplicate contrast pair"),
            (lambda pairs: pairs[0].update(background="radius.medium"), "must name a color"),
        ]:
            contract = copy.deepcopy(CONTRACT)
            edit(contract["contrastPairs"])
            self.assertTrue(any(expected in msg for msg in check.token_errors(contract, self.catalogue)))

    def test_the_reviewed_pairs_and_their_roles(self):
        pairs = {(pair["foreground"], pair["background"]): pair["role"] for pair in CONTRACT["contrastPairs"]}
        expected = {(text, surface): role
                    for text, role in [("color.text.primary", "text"), ("color.text.secondary", "text"),
                                       ("color.focus.ring", "graphic"), ("player.focus.ring", "graphic")]
                    for surface in ["color.surface.base", "color.surface.elevated"]}
        expected["color.control.foreground", "color.control.background"] = "text"
        for suffix in ["", ".hover", ".focus", ".pressed", ".disabled"]:
            expected["player.button.foreground" + suffix, "player.button.background" + suffix] = (
                "exempt" if suffix == ".disabled" else "text")
        self.assertEqual(pairs, expected)

    def test_dimension_ranges_cover_each_density_with_ordered_bounds(self):
        for edit, expected in [
            (lambda densities: densities.pop("tablet"), "every density"),
            (lambda densities: densities["tv"].update(maximum=1), "invalid bounds"),
        ]:
            contract = copy.deepcopy(CONTRACT)
            edit(contract["dimensionRanges"]["target.minimum"])
            self.assertTrue(any(expected in msg for msg in check.token_errors(contract, self.catalogue)))

    def test_metadata_and_default_aliases_match_the_staged_sources(self):
        for field, value in [
            ("description", ""), ("stability", "new"), ("defaultAlias", "player.focus.ring"),
        ]:
            contract = copy.deepcopy(CONTRACT)
            contract["tokenMetadata"]["player.button.background"][field] = value
            self.assertTrue(any("player.button.background" in m for m in check.token_errors(contract, self.catalogue)))

    def test_design_rejects_authored_values_even_under_an_unexpected_filename(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = pathlib.Path(temporary)
            contract = directory / "contract"
            contract.mkdir()
            data = contract / "extra.json"
            for value in ['{"token": {"$value": ["Avenir Next"]}}', '{"size": {"value": 44, "unit": "px"}}',
                          '{"palette": [{"colorSpace": "srgb", "components": [0,0,0]}]}']:
                data.write_text(value, encoding="utf-8")
                self.assertTrue(any("authored theme values" in m for m in check.design_value_errors(directory)))

    def test_design_skips_the_theme_corpus_cases(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = pathlib.Path(temporary)
            case = directory / "contract" / "corpus" / "cases" / "duplicate" / "files"
            case.mkdir(parents=True)
            (case / "theme.json").write_text('{"format": 1, "format": 2}', encoding="utf-8")
            (case.parent.parent.parent / "base.tokens.json").write_text('{"a": {"$value": 1}}', encoding="utf-8")
            self.assertEqual(check.design_value_errors(directory), [])

    def test_the_icon_set_matches_the_contract(self):
        document = check.load_json(ROOT / "design/icons/icons.json")
        self.assertEqual(check.icon_set_errors(CONTRACT, document), [])
        document["icons"].append({"name": "rewind", "id": "Rewind", "path": "M 0 0"})
        self.assertTrue(any("rewind" in m for m in check.icon_set_errors(CONTRACT, document)))


if __name__ == "__main__":
    unittest.main()
