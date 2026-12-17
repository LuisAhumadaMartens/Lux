import contextlib
import io
import json
import stat
import sys
import tempfile
import unittest
from pathlib import Path

import observability_overhead as report


def document(series, library_build_type="release"):
    benchmarks = []
    for name, values in series.items():
        for index, value in enumerate(values):
            benchmarks.append({
                "name": name,
                "run_type": "iteration",
                "repetition_index": index,
                "time_unit": "ns",
                "cpu_time": value,
            })
        benchmarks.append({
            "name": f"{name}_mean",
            "run_type": "aggregate",
            "time_unit": "ns",
            "cpu_time": sum(values) / len(values),
        })
    return {
        "context": {
            "host_name": "reference",
            "num_cpus": 8,
            "cpu_scaling_enabled": False,
            "library_version": "v1.9.5",
            "library_build_type": library_build_type,
        },
        "benchmarks": benchmarks,
    }


def spread(centre, width, count=5):
    step = 2.0 * width / (count - 1)
    return [centre - width + step * index for index in range(count)]


def disabled_document(offset_large=0.0, offset_small=0.0, **kwargs):
    return document({
        "NoObservabilityBaseline/16384": spread(24000.0, 100.0),
        "RuntimeDisabledObservability/16384":
            spread(24000.0 + offset_large, 100.0),
        "NoObservabilityBaseline/256": spread(350.0, 2.0),
        "RuntimeDisabledObservability/256": spread(350.0 + offset_small, 2.0),
    }, **kwargs)


def enabled_document(percent_large=0.0, percent_small=0.0, width=100.0):
    return document({
        "TraceCaptureDisabledReference/16384": spread(24000.0, width),
        "TraceCaptureEnabled/16384":
            spread(24000.0 * (1 + percent_large / 100.0), width),
        "TraceCaptureDisabledReference/256": spread(350.0, 2.0),
        "TraceCaptureEnabled/256":
            spread(350.0 * (1 + percent_small / 100.0), 2.0),
    })


SETTINGS = {"repetitions": 5, "min_time": "0.1s", "interleaving": True}


class SamplesTest(unittest.TestCase):
    def test_aggregates_are_ignored(self):
        samples = report.load_samples(disabled_document())
        self.assertEqual(len(samples["NoObservabilityBaseline/16384"]), 5)
        self.assertNotIn("NoObservabilityBaseline/16384_mean", samples)

    def test_other_time_units_are_rejected(self):
        broken = disabled_document()
        broken["benchmarks"][0]["time_unit"] = "us"
        with self.assertRaises(report.ReportError):
            report.load_samples(broken)

    def test_summary_needs_two_repetitions(self):
        with self.assertRaises(report.ReportError):
            report.summarise([1.0])

    def test_summary_statistics(self):
        summary = report.summarise([10.0, 20.0, 30.0])
        self.assertEqual(summary["mean_ns"], 20.0)
        self.assertEqual(summary["median_ns"], 20.0)
        self.assertEqual(summary["stddev_ns"], 10.0)
        self.assertEqual(summary["min_ns"], 10.0)
        self.assertEqual(summary["max_ns"], 30.0)

    def test_unit_size_comes_from_the_benchmark_argument(self):
        self.assertEqual(report.unit_bytes("Name/16384"), 16384)
        with self.assertRaises(report.ReportError):
            report.unit_bytes("Name")


class DisabledCriterionTest(unittest.TestCase):
    def section(self, **kwargs):
        return report.disabled_section(
            report.load_samples(disabled_document(**kwargs)))

    def test_difference_inside_the_noise_is_met(self):
        section = self.section(offset_large=20.0, offset_small=-0.5)
        self.assertTrue(section["met"])
        self.assertTrue(all(row["within_noise"] for row in section["rows"]))

    def test_difference_outside_the_noise_is_not_met(self):
        section = self.section(offset_large=800.0)
        self.assertFalse(section["met"])
        large = [row for row in section["rows"]
                 if row["unit_bytes"] == 16384][0]
        self.assertFalse(large["within_noise"])
        self.assertAlmostEqual(large["overhead_percent"], 800.0 / 240.0)

    def test_a_missing_candidate_is_an_error(self):
        broken = disabled_document()
        broken["benchmarks"] = [
            entry for entry in broken["benchmarks"]
            if not entry["name"].startswith("RuntimeDisabledObservability/256")]
        with self.assertRaises(report.ReportError):
            report.disabled_section(report.load_samples(broken))

    def test_an_empty_document_is_an_error(self):
        with self.assertRaises(report.ReportError):
            report.disabled_section({})


class EnabledCriterionTest(unittest.TestCase):
    def section(self, **kwargs):
        return report.enabled_section(
            report.load_samples(enabled_document(**kwargs)))

    def test_overhead_at_the_budget_is_met(self):
        section = self.section(percent_large=3.0)
        self.assertTrue(section["met"])
        self.assertTrue(section["conclusive"])

    def test_overhead_above_the_budget_is_not_met(self):
        self.assertFalse(self.section(percent_large=3.5)["met"])

    def test_only_the_largest_unit_is_gated(self):
        section = self.section(percent_large=1.0, percent_small=15.0)
        self.assertTrue(section["met"])
        gated = {row["unit_bytes"]: row["gated"] for row in section["rows"]}
        self.assertEqual(gated, {256: False, 16384: True})

    def test_noise_above_the_budget_is_inconclusive(self):
        section = self.section(percent_large=0.0, width=1500.0)
        self.assertTrue(section["met"])
        self.assertFalse(section["conclusive"])
        self.assertEqual(report.verdict(section),
                         "inconclusive, noise above the budget")
        self.assertFalse(report.passed(section))


class ReportTest(unittest.TestCase):
    def test_the_report_names_both_sections_and_the_settings(self):
        built = report.build_report(
            disabled_document(), enabled_document(), SETTINGS)
        self.assertEqual(built["settings"], SETTINGS)
        self.assertEqual(built["context"]["disabled"]["host_name"],
                         "reference")
        self.assertEqual(built["warnings"], [])
        text = report.render_markdown(built)
        self.assertIn("## Runtime-disabled observability: met", text)
        self.assertIn("## Enabled tracing: met", text)
        self.assertIn("| 16384 |", text)
        self.assertIn("5 repetitions of at least 0.1s", text)

    def test_unoptimised_benchmarks_are_flagged(self):
        built = report.build_report(
            disabled_document(library_build_type="debug"),
            enabled_document(), SETTINGS)
        self.assertEqual(len(built["warnings"]), 1)
        self.assertIn("without optimisation", built["warnings"][0])
        self.assertIn("Warning:", report.render_markdown(built))

    def test_frequency_scaling_is_flagged(self):
        scaled = enabled_document()
        scaled["context"]["cpu_scaling_enabled"] = True
        built = report.build_report(disabled_document(), scaled, SETTINGS)
        self.assertEqual(len(built["warnings"]), 1)
        self.assertIn("frequency scaling", built["warnings"][0])


class CommandLineTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def write(self, name, content):
        path = self.root / name
        path.write_text(json.dumps(content), encoding="utf-8")
        return path

    def run_main(self, arguments):
        output = io.StringIO()
        errors = io.StringIO()
        with contextlib.redirect_stdout(output), \
                contextlib.redirect_stderr(errors):
            try:
                code = report.main(arguments)
            except SystemExit as error:
                code = error.code
        return code, output.getvalue(), errors.getvalue()

    def files(self, disabled, enabled):
        return [
            "--disabled-json", str(self.write("d.json", disabled)),
            "--enabled-json", str(self.write("e.json", enabled)),
            "--output-dir", str(self.root / "out"),
        ]

    def test_result_files_produce_both_outputs(self):
        code, output, _ = self.run_main(
            self.files(disabled_document(), enabled_document()))
        self.assertEqual(code, 0)
        self.assertIn("# Observability overhead report", output)
        saved = json.loads(
            (self.root / "out" / "observability_overhead.json").read_text())
        self.assertTrue(saved["enabled"]["met"])
        self.assertTrue(
            (self.root / "out" / "observability_overhead.md").exists())

    def test_a_missed_budget_exits_zero_unless_enforced(self):
        arguments = self.files(
            disabled_document(), enabled_document(percent_large=10.0))
        self.assertEqual(self.run_main(arguments)[0], 0)
        self.assertEqual(self.run_main(arguments + ["--enforce"])[0], 1)

    def test_enforce_passes_when_both_criteria_hold(self):
        arguments = self.files(disabled_document(), enabled_document())
        self.assertEqual(self.run_main(arguments + ["--enforce"])[0], 0)

    def test_malformed_input_exits_two(self):
        broken = self.root / "broken.json"
        broken.write_text("not json", encoding="utf-8")
        code, _, errors = self.run_main([
            "--disabled-json", str(broken), "--enabled-json", str(broken),
            "--output-dir", str(self.root / "out")])
        self.assertEqual(code, 2)
        self.assertIn("cannot read", errors)

    def test_missing_inputs_are_rejected(self):
        code, _, _ = self.run_main(["--output-dir", str(self.root / "out")])
        self.assertEqual(code, 2)

    def test_a_build_directory_and_files_cannot_be_mixed(self):
        code, _, _ = self.run_main([
            "--build-dir", str(self.root), "--disabled-json", "d.json",
            "--output-dir", str(self.root / "out")])
        self.assertEqual(code, 2)

    def test_one_repetition_is_rejected(self):
        code, _, _ = self.run_main(
            self.files(disabled_document(), enabled_document())
            + ["--repetitions", "1"])
        self.assertEqual(code, 2)

    def install_fake(self, name, content):
        directory = self.root / "build" / report.BENCHMARK_DIRECTORY
        directory.mkdir(parents=True, exist_ok=True)
        path = directory / name
        path.write_text(
            f"#!{sys.executable}\nimport sys\n"
            f"print({json.dumps(json.dumps(content))})\n"
            "sys.stderr.write(' '.join(sys.argv[1:]))\n",
            encoding="utf-8")
        path.chmod(path.stat().st_mode | stat.S_IXUSR)

    @unittest.skipIf(sys.platform == "win32", "fake benchmarks use a POSIX shebang")
    def test_build_directory_runs_both_executables(self):
        self.install_fake(report.DISABLED_EXECUTABLE, disabled_document())
        self.install_fake(report.ENABLED_EXECUTABLE, enabled_document())
        code, output, _ = self.run_main([
            "--build-dir", str(self.root / "build"),
            "--output-dir", str(self.root / "out"),
            "--repetitions", "5", "--min-time", "0.1s"])
        self.assertEqual(code, 0)
        self.assertIn("## Enabled tracing: met", output)
        self.assertTrue((self.root / "out" / "trace_disabled.json").exists())
        self.assertTrue((self.root / "out" / "trace_enabled.json").exists())

    @unittest.skipIf(sys.platform == "win32", "fake benchmarks use a POSIX shebang")
    def test_a_failing_executable_is_reported(self):
        directory = self.root / "build" / report.BENCHMARK_DIRECTORY
        directory.mkdir(parents=True)
        for name in (report.DISABLED_EXECUTABLE, report.ENABLED_EXECUTABLE):
            path = directory / name
            path.write_text(f"#!{sys.executable}\nimport sys\nsys.exit(3)\n",
                            encoding="utf-8")
            path.chmod(path.stat().st_mode | stat.S_IXUSR)
        code, _, errors = self.run_main([
            "--build-dir", str(self.root / "build"),
            "--output-dir", str(self.root / "out")])
        self.assertEqual(code, 2)
        self.assertIn("exited with 3", errors)


if __name__ == "__main__":
    unittest.main()
