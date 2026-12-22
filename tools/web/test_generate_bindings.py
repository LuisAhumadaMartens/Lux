import json
import pathlib
import re
import sys
import tomllib
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).parent))

import generate_bindings

ROOT = generate_bindings.ROOT


def abi_event_names():
    schema = tomllib.loads(
        (ROOT / "tools/settings/abi/schema.toml").read_text(encoding="utf-8"))
    (enum,) = [e for e in schema["enums"] if e["name"] == "LuxEventType"]
    return [value["c_name"].lower() for value in enum["values"]]


def runtime_event_names():
    source = (ROOT / "web/lux.mjs").read_text(encoding="utf-8")
    block = re.search(r"const eventNames = \[(.*?)\];", source, re.S).group(1)
    return re.findall(r'"([a-z]+)"', block)


def abi_can_play_type_values():
    schema = tomllib.loads(
        (ROOT / "tools/settings/abi/schema.toml").read_text(encoding="utf-8"))
    (enum,) = [e for e in schema["enums"] if e["name"] == "LuxCanPlayType"]
    return [(value["c_name"], value["value"]) for value in enum["values"]]


def runtime_can_play_type_results():
    source = (ROOT / "web/lux.mjs").read_text(encoding="utf-8")
    block = re.search(
        r"const canPlayTypeResults = \[(.*?)\];", source, re.S).group(1)
    return re.findall(r'"([a-z]*)"', block)


class BindingsGeneratorTest(unittest.TestCase):
    def test_committed_declarations_are_current(self):
        self.assertEqual(
            generate_bindings.OUTPUT.read_text(encoding="utf-8"),
            generate_bindings.render())

    def test_event_map_matches_the_abi_and_the_runtime(self):
        spec = json.loads(generate_bindings.SPEC.read_text(encoding="utf-8"))
        native = [name for name in spec["events"]
                  if name not in generate_bindings.EVENT_DETAILS]
        self.assertEqual(native, abi_event_names())
        self.assertEqual(native, runtime_event_names())
        self.assertEqual(
            spec["events"][len(native):], list(generate_bindings.EVENT_DETAILS))

    def test_can_play_type_matches_the_abi_and_the_runtime(self):
        self.assertEqual(
            abi_can_play_type_values(),
            [("NONE", 0), ("MAYBE", 1), ("PROBABLY", 2)])
        results = runtime_can_play_type_results()
        self.assertEqual(results, ["", "maybe", "probably"])
        spec = json.loads(generate_bindings.SPEC.read_text(encoding="utf-8"))
        (signature,) = [
            text for name, text in spec["methods"] if name == "canPlayType"]
        self.assertEqual(
            signature,
            "(type: string): " + " | ".join(f'"{r}"' for r in results))

    def test_every_event_has_a_typed_entry(self):
        output = generate_bindings.render()
        for name in abi_event_names():
            self.assertIn(
                f'  {name}: CustomEvent<LuxEventData<"{name}">>;', output)

    def test_listeners_are_typed_by_the_event_map(self):
        output = generate_bindings.render()
        self.assertIn("addEventListener<K extends keyof LuxPlayerEventMap>",
                      output)
        self.assertIn("removeEventListener<K extends keyof LuxPlayerEventMap>",
                      output)

    def test_settings_accessors_are_typed_by_the_generated_values(self):
        output = generate_bindings.render()
        self.assertIn("getSetting<K extends LuxSettingKey>(key: K): "
                      "LuxSettingValues[K];", output)
        self.assertIn("setSetting<K extends LuxSettingKey>(key: K, value: "
                      "LuxSettingValues[K]): void;", output)

    def test_layered_settings_accessors_are_typed_by_the_generated_values(self):
        output = generate_bindings.render()
        self.assertIn("setAppSetting<K extends LuxSettingKey>(key: K, value: "
                      "LuxSettingValues[K]): void;", output)
        self.assertIn("resetUserSetting(key: LuxSettingKey): void;", output)

    def test_declarations_contain_no_any(self):
        self.assertIsNone(re.search(r"\bany\b", generate_bindings.render()))

    def test_declarations_contain_no_comments(self):
        output = generate_bindings.render()
        self.assertNotIn("//", output)
        self.assertNotIn("/*", output)


if __name__ == "__main__":
    unittest.main()
