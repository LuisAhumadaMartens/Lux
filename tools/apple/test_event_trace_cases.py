import pathlib
import tempfile
import unittest

from event_trace_cases import ACTIONS, TRACES, parse, render, swift_string


def parse_text(text, name="sample"):
    with tempfile.TemporaryDirectory() as directory:
        path = pathlib.Path(directory) / f"{name}.trace"
        path.write_text(text, encoding="utf-8")
        return parse(path)


class EventTraceCasesTest(unittest.TestCase):
    def test_parses_steps_arguments_and_ignored_events(self):
        trace = parse_text(
            "scenario: sample\nprovenance: html-spec x\nignore: progress suspend\n\n"
            "step: set_src 3000\nexpect: loadstart\nstep: open\nexpect:\n")
        self.assertEqual(trace["ignored"], ["progress", "suspend"])
        self.assertEqual(
            trace["steps"],
            [{"action": "set_src", "argument": 3000.0, "expected": ["loadstart"]},
             {"action": "open", "argument": None, "expected": []}])

    def test_rejects_malformed_traces(self):
        header = "scenario: sample\nprovenance: html-spec x\n"
        for text in (
                "nonsense\n",
                header + "bogus: 1\n",
                header + "expect: a\n",
                header + "step: open\nstep: play\nexpect:\n",
                header + "step: open\n",
                header + "step: fly\nexpect:\n",
                header + "step: seek\nexpect:\n",
                header + "step: seek soon\nexpect:\n",
                header + "step: open 1\nexpect:\n",
                header + "step:\nexpect:\n",
                "scenario: other\nprovenance: p\nstep: open\nexpect:\n",
                "scenario: sample\nstep: open\nexpect:\n",
                header):
            with self.subTest(text=text):
                with self.assertRaises(SystemExit):
                    parse_text(text)

    def test_render_writes_each_step_as_a_literal(self):
        output = render([{
            "name": 'odd"name',
            "ignored": ["progress"],
            "steps": [
                {"action": "seek", "argument": 1.5, "expected": ["seeking", "result:ok"]},
                {"action": "open", "argument": None, "expected": []},
            ],
        }])
        self.assertIn('name: "odd\\"name"', output)
        self.assertIn('ignored: ["progress"]', output)
        self.assertIn(
            'EventTraceStep(action: "seek", argument: 1.5, expected: ["seeking", "result:ok"]),', output)
        self.assertIn('EventTraceStep(action: "open", argument: 0, expected: []),', output)
        self.assertEqual(swift_string("a\\(b)"), '"a\\\\(b)"')

    def test_every_recorded_trace_uses_the_known_vocabulary(self):
        traces = [parse(path) for path in sorted(TRACES.glob("*.trace"))]
        self.assertGreaterEqual(len(traces), 8)
        used = {step["action"] for trace in traces for step in trace["steps"]}
        self.assertLessEqual(used, set(ACTIONS))


if __name__ == "__main__":
    unittest.main()
