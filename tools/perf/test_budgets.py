import contextlib
import copy
import functools
import io
import json
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import budgets
import instruction_count
import live_start
import playback_profile
import rebuffer
import seek_latency

CODEOWNERS_TEXT = "* @maintainer\n"


def entry(**overrides):
    result = {
        "id": "bench-parse", "title": "Parse a playlist of 100 segments", "platform": "desktop",
        "device_class": "mac", "metric": "microbenchmark", "unit": "ns", "status": "measured",
        "owner": "maintainer", "gate": "device", "source": "benchmark:parser_benchmark:Parse/100",
        "baseline": 100, "baselined": "2026-12-15", "limit": 200,
    }
    result.update(overrides)
    return result


def gpu_entry():
    return entry(id="ambient-gpu", metric="gpu",
                 source="gpu-time:parser_benchmark:Ambient/height:1080")


def pending(identifier, metric, **overrides):
    result = {
        "id": identifier, "title": f"Pending budget for {metric}", "platform": "android",
        "device_class": "mac", "metric": metric, "unit": "ms", "status": "pending",
        "owner": "maintainer", "gate": "device",
        "reason": "Needs the reference device, which is not provisioned yet.",
    }
    result.update(overrides)
    return result


def document(*entries):
    covered = {item["metric"] for item in entries}
    filler = [pending(f"pending-{metric}", metric)
              for metric in budgets.METRICS if metric not in covered]
    return {
        "schema": 1,
        "device_classes": {"mac": "A reference Mac used by the unit tests."},
        "budgets": list(entries) + filler,
    }


def make_root(root, codeowners=CODEOWNERS_TEXT):
    (root / ".github").mkdir()
    (root / ".github" / "CODEOWNERS").write_text(codeowners, encoding="utf-8")
    (root / "tools" / "wasm").mkdir(parents=True)
    (root / "tools" / "site" / "scripts").mkdir(parents=True)
    (root / "tools" / "wasm" / "size-budgets.json").write_text(
        json.dumps({"wasm-release": {"wasm": {"raw": 900, "gzip": 400, "brotli": 300},
                                     "mjs": {"raw": 90, "gzip": 40, "brotli": 30}}}),
        encoding="utf-8")
    (root / "tools" / "site" / "scripts" / "wasm-startup-report-budgets.json").write_text(
        json.dumps({"wasmHeapBudgets": {"wasm-release": 5000},
                    "jsHeapBudgets": {"wasm-release": 700}}), encoding="utf-8")
    (root / "check.mjs").write_text("", encoding="utf-8")


class RepositoryBudgetsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.document = budgets.load_budgets(budgets.DEFAULT_BUDGETS)

    def test_checked_in_budgets_are_valid(self):
        self.assertEqual(budgets.validate(self.document), [])

    def test_every_wasm_size_limit_has_one_measured_budget(self):
        limits = json.loads(budgets.WASM_SIZE_BUDGETS.read_text(encoding="utf-8"))
        enforced_sources = [
            f"wasm-size:{variant}:{artifact}:{encoding}"
            for variant, artifacts in limits.items()
            for artifact, encodings in artifacts.items()
            for encoding in encodings
        ]
        registered_sources = [
            item["source"] for item in budgets.gated(self.document, ("ci",))
            if item["source"].startswith("wasm-size:")
        ]
        self.assertCountEqual(registered_sources, enforced_sources)

    def test_every_measured_budget_has_a_baseline_owner_and_date(self):
        measured = [item for item in self.document["budgets"] if item["status"] == "measured"]
        self.assertGreater(len(measured), 20)
        for item in measured:
            self.assertGreaterEqual(item["baseline"], 0, item["id"])
            if item["metric"] != "dropped-frames":
                self.assertGreater(item["baseline"], 0, item["id"])
            self.assertTrue(item["owner"], item["id"])
            self.assertTrue(item["baselined"], item["id"])

    def test_every_pending_budget_says_why(self):
        pending_entries = [item for item in self.document["budgets"] if item["status"] == "pending"]
        self.assertTrue(pending_entries)
        for item in pending_entries:
            self.assertNotIn("baseline", item)
            self.assertGreaterEqual(len(item["reason"]), 20, item["id"])

    def test_baselines_pass_their_own_gates(self):
        values = {item["id"]: item["baseline"] for item in budgets.gated(self.document, budgets.GATES)}
        self.assertEqual(budgets.compare(self.document, values), [])

    def test_a_seeded_regression_fails_every_gated_metric(self):
        gated = budgets.gated(self.document, ("ci", "device"))
        self.assertGreater(len(gated), 20)
        kinds = set()
        for item in gated:
            kinds.add(budgets.split_source(item["source"])[0])
            values = {other["id"]: other["baseline"] for other in gated}
            values[item["id"]] = item["limit"] + 1
            failures = budgets.compare(self.document, values)
            self.assertEqual(len(failures), 1, item["id"])
            self.assertIn(item["id"], failures[0])
        self.assertTrue({"benchmark", "callgrind", "file-size", "wasm-size", "wasm-memory",
                         "js-heap", "first-frame"} <= kinds)

    def test_the_microbenchmark_sources_name_real_benchmarks(self):
        root = budgets.ROOT
        requests = [*budgets.benchmark_requests(self.document).items(),
                    *budgets.benchmark_requests(self.document, "callgrind").items()]
        for executable, wanted in requests:
            sources = list(root.rglob(f"{executable}.cc"))
            self.assertEqual(len(sources), 1, executable)
            text = sources[0].read_text(encoding="utf-8")
            for name in wanted:
                self.assertIn(name.partition("/")[0], text, f"{executable}: {name}")


class ValidateTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        make_root(self.root)

    def problems(self, doc):
        return budgets.validate(doc, self.root)

    def test_a_complete_document_is_valid(self):
        self.assertEqual(self.problems(document(entry())), [])

    def test_rejects_a_missing_baseline(self):
        item = entry()
        del item["baseline"]
        self.assertIn("bench-parse: missing field 'baseline'", self.problems(document(item)))

    def test_rejects_a_limit_below_the_baseline(self):
        self.assertTrue(any("below the baseline" in problem
                            for problem in self.problems(document(entry(limit=50)))))

    def test_rejects_a_gate_without_a_limit(self):
        item = entry()
        del item["limit"]
        self.assertTrue(any("needs a positive integer limit" in problem
                            for problem in self.problems(document(item))))

    def test_a_report_gate_has_no_limit(self):
        self.assertTrue(any("report gate has no limit" in problem
                            for problem in self.problems(document(entry(gate="report")))))

    def test_rejects_an_owner_outside_codeowners(self):
        problems = self.problems(document(entry(owner="stranger")))
        self.assertTrue(any("not in .github/CODEOWNERS" in problem for problem in problems))

    def test_rejects_a_duplicate_id(self):
        problems = self.problems(document(entry(), entry()))
        self.assertIn("bench-parse: duplicate id", problems)

    def test_rejects_an_unknown_device_class(self):
        problems = self.problems(document(entry(device_class="phone")))
        self.assertTrue(any("device_class 'phone' is not defined" in problem for problem in problems))

    def test_rejects_an_unused_device_class(self):
        doc = document(entry())
        doc["device_classes"]["spare"] = "A device class that no budget refers to."
        self.assertIn("device class 'spare' is used by no budget", self.problems(doc))

    def test_requires_every_metric_to_be_covered(self):
        doc = document(entry())
        doc["budgets"] = [item for item in doc["budgets"] if item["metric"] != "seek-latency"]
        self.assertIn("no budget covers the metric 'seek-latency'", self.problems(doc))

    def test_a_pending_budget_needs_a_reason_and_no_baseline(self):
        item = pending("pending-ttff", "ttff", baseline=5)
        problems = self.problems(document(entry(), item))
        self.assertTrue(any("unexpected field 'baseline'" in problem for problem in problems))
        short = pending("pending-ttff", "ttff", reason="later")
        self.assertTrue(any("reason of at least 20" in problem
                            for problem in self.problems(document(entry(), short))))

    def test_a_ci_gate_names_an_existing_file(self):
        good = entry(gate="ci", enforced_by="check.mjs")
        self.assertEqual(self.problems(document(good)), [])
        bad = entry(gate="ci", enforced_by="missing.mjs")
        self.assertTrue(any("enforced_by must name an existing file" in problem
                            for problem in self.problems(document(bad))))

    def test_rejects_a_bad_source(self):
        for source in ("benchmark:only", "nothing", "file-size:", "wasm-size:a:b"):
            problems = self.problems(document(entry(source=source)))
            self.assertTrue(any("source" in problem for problem in problems), source)

    def test_a_first_frame_budget_names_a_mode_and_an_existing_fixture(self):
        (self.root / "clip.mp4").write_bytes(b"x")
        good = entry(metric="ttff", unit="ms", source="first-frame:cold:clip.mp4")
        self.assertEqual(self.problems(document(good)), [])
        for source in ("first-frame:hot:clip.mp4", "first-frame:warm:missing.mp4",
                       "first-frame:warm"):
            problems = self.problems(document(entry(metric="ttff", unit="ms", source=source)))
            self.assertTrue(any("first-frame" in problem or "source" in problem
                                for problem in problems), source)

    def test_a_first_frame_budget_is_a_ttff_budget_in_milliseconds(self):
        (self.root / "clip.mp4").write_bytes(b"x")
        for overrides in ({"metric": "cpu", "unit": "ms"}, {"metric": "ttff", "unit": "ns"}):
            problems = self.problems(document(entry(source="first-frame:warm:clip.mp4",
                                                    **overrides)))
            self.assertTrue(any("ttff budgets in ms" in problem for problem in problems))

    def test_a_live_first_frame_budget_is_a_cold_or_warm_ttff_budget(self):
        good = entry(metric="ttff", unit="ms", source="live-first-frame:cold")
        self.assertEqual(self.problems(document(good)), [])
        for overrides in ({"source": "live-first-frame:hot"}, {"source": "live-first-frame"},
                          {"metric": "cpu"}, {"unit": "ns"}):
            item = entry(**{"metric": "ttff", "unit": "ms", "source": "live-first-frame:warm",
                            **overrides})
            problems = self.problems(document(item))
            self.assertTrue(any("live-first-frame" in problem or "source" in problem
                                for problem in problems), overrides)

    def test_a_playback_profile_budget_names_a_profile_and_a_matching_measure(self):
        good = entry(metric="cpu", unit="percent", source="playback-profile:1080p60:cpu")
        self.assertEqual(self.problems(document(good)), [])
        for overrides in ({"source": "playback-profile:480p24:cpu"},
                          {"source": "playback-profile:1080p60:gpu"},
                          {"source": "playback-profile:1080p60:memory"},
                          {"unit": "bytes"}, {"gate": "report", "limit": None}):
            candidate = copy.deepcopy(good)
            candidate.update(overrides)
            if candidate.get("limit", 1) is None:
                del candidate["limit"]
            problems = self.problems(document(candidate))
            self.assertTrue(any("playback-profile" in problem for problem in problems), overrides)

    def test_a_seek_latency_budget_names_a_profile_and_a_statistic(self):
        good = entry(metric="seek-latency", unit="ms", source="seek-latency:1080p60:average")
        self.assertEqual(self.problems(document(good)), [])
        for overrides in ({"source": "seek-latency:480p24:average"},
                          {"source": "seek-latency:1080p60:median"},
                          {"unit": "ns"}, {"metric": "ttff"}, {"gate": "report", "limit": None}):
            candidate = copy.deepcopy(good)
            candidate.update(overrides)
            if candidate.get("limit", 1) is None:
                del candidate["limit"]
            problems = self.problems(document(candidate))
            self.assertTrue(any("seek-latency" in problem for problem in problems), overrides)

    def test_a_rebuffer_budget_names_a_profile_and_a_link_rate(self):
        good = entry(metric="rebuffer-ratio", unit="permille", source="rebuffer:1080p60:80")
        self.assertEqual(self.problems(document(good)), [])
        for overrides in ({"source": "rebuffer:480p24:80"}, {"source": "rebuffer:1080p60:eighty"},
                          {"source": "rebuffer:1080p60:5"}, {"source": "rebuffer:1080p60:100"},
                          {"source": "rebuffer:1080p60:8.5"}, {"unit": "percent"}, {"metric": "ttff"},
                          {"gate": "report", "limit": None}):
            candidate = copy.deepcopy(good)
            candidate.update(overrides)
            if candidate.get("limit", 1) is None:
                del candidate["limit"]
            problems = self.problems(document(candidate))
            self.assertTrue(any("rebuffer" in problem for problem in problems), overrides)

    def test_only_a_dropped_frames_baseline_may_be_zero(self):
        dropped = entry(metric="dropped-frames", unit="count", baseline=0, limit=5,
                        source="playback-profile:1080p60:dropped-frames")
        self.assertEqual(self.problems(document(dropped)), [])
        problems = self.problems(document(entry(baseline=0)))
        self.assertTrue(any("baseline must be an integer of at least 1" in problem
                            for problem in problems))

    def test_a_gpu_time_budget_is_a_device_budget_in_nanoseconds(self):
        good = entry(metric="gpu", source="gpu-time:ambient_benchmark:Ambient/height:1080")
        self.assertEqual(self.problems(document(good)), [])
        for overrides in ({"metric": "microbenchmark"}, {"unit": "ms"}, {"gate": "report"},
                          {"source": "gpu-time:ambient_benchmark"}):
            problems = self.problems(document({**good, **overrides}))
            self.assertTrue(any("gpu-time" in problem for problem in problems), overrides)

    def test_a_gpu_use_budget_is_a_device_budget_in_permille(self):
        good = entry(metric="gpu", unit="permille", source="gpu-use:playback_benchmark:Playback/h:1")
        self.assertEqual(self.problems(document(good)), [])
        for overrides in ({"metric": "cpu"}, {"unit": "ns"}, {"gate": "report"},
                          {"source": "gpu-use:playback_benchmark"}):
            problems = self.problems(document({**good, **overrides}))
            self.assertTrue(any("gpu-use" in problem for problem in problems), overrides)

    def test_wasm_limits_follow_the_checked_in_budgets(self):
        good = entry(source="wasm-size:wasm-release:wasm:brotli", gate="ci", baseline=250,
                     limit=300, enforced_by="check.mjs", metric="package-size", unit="bytes")
        self.assertEqual(self.problems(document(good)), [])
        drifted = copy.deepcopy(good)
        drifted["limit"] = 310
        self.assertTrue(any("differs from the checked-in budget 300" in problem
                            for problem in self.problems(document(drifted))))

    def test_memory_limits_follow_the_startup_budgets(self):
        base = {"gate": "ci", "enforced_by": "check.mjs", "unit": "bytes", "baseline": 600}
        heap = entry(source="js-heap:wasm-release", limit=700, metric="memory", **base)
        self.assertEqual(self.problems(document(heap)), [])
        wrong = entry(source="wasm-memory:wasm-release", limit=700, metric="peak-memory", **base)
        self.assertTrue(any("differs from the checked-in budget 5000" in problem
                            for problem in self.problems(document(wrong))))


class CompareTest(unittest.TestCase):
    def setUp(self):
        self.doc = document(entry(), entry(id="bench-other", gate="report", limit=None))
        del self.doc["budgets"][1]["limit"]

    def test_within_the_limit_passes_and_the_limit_itself_passes(self):
        self.assertEqual(budgets.compare(self.doc, {"bench-parse": 200}), [])

    def test_above_the_limit_fails_with_the_baseline_in_the_message(self):
        failures = budgets.compare(self.doc, {"bench-parse": 201})
        self.assertEqual(len(failures), 1)
        self.assertIn("exceeds the limit 200 (baseline 100)", failures[0])

    def test_a_missing_measurement_fails_unless_allowed(self):
        self.assertEqual(budgets.compare(self.doc, {}), ["bench-parse: no measurement"])
        self.assertEqual(budgets.compare(self.doc, {}, allow_missing=True), [])

    def test_invalid_measurements_fail(self):
        for value in (-1, "fast", True):
            self.assertIn("invalid measurement", budgets.compare(self.doc, {"bench-parse": value})[0])

    def test_report_gates_are_never_compared(self):
        self.assertEqual(budgets.compare(self.doc, {"bench-parse": 1, "bench-other": 10 ** 9}), [])

    def test_the_gate_selection_filters_entries(self):
        self.assertEqual(budgets.compare(self.doc, {}, gates=("ci",)), [])


class CollectTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.build = self.root / "build" / "test"
        self.build.mkdir(parents=True)

    def fake_benchmark(self, runs):
        script = self.build / "parser_benchmark"
        payload = json.dumps({"benchmarks": runs})
        script.write_text(
            "#!/bin/sh\n"
            "for argument in \"$@\"; do\n"
            "  case \"$argument\" in --benchmark_out=*) out=\"${argument#--benchmark_out=}\";; esac\n"
            "done\n"
            f"cat > \"$out\" <<'JSON'\n{payload}\nJSON\n", encoding="utf-8")
        script.chmod(script.stat().st_mode | stat.S_IXUSR)

    @staticmethod
    def runs(name, times, unit="ns"):
        return [{"name": name, "run_type": "iteration", "cpu_time": value, "time_unit": unit}
                for value in times] + [{"name": name + "_mean", "run_type": "aggregate",
                                        "cpu_time": 1e9, "time_unit": unit}]

    @unittest.skipIf(sys.platform == "win32", "fake benchmarks use a POSIX shebang")
    def test_collects_the_median_cpu_time_in_nanoseconds(self):
        self.fake_benchmark(self.runs("Parse/100", [100, 900, 120, 130, 110], unit="ns"))
        values = budgets.collect_benchmarks(document(entry()), self.root / "build")
        self.assertEqual(values, {"bench-parse": 120})

    @unittest.skipIf(sys.platform == "win32", "fake benchmarks use a POSIX shebang")
    def test_converts_other_time_units(self):
        self.fake_benchmark(self.runs("Parse/100", [1, 1, 1], unit="us"))
        values = budgets.collect_benchmarks(document(entry()), self.root / "build")
        self.assertEqual(values, {"bench-parse": 1000})

    @unittest.skipIf(sys.platform == "win32", "fake benchmarks use a POSIX shebang")
    def test_a_missing_benchmark_is_an_error(self):
        self.fake_benchmark(self.runs("Other/1", [1, 2, 3]))
        with self.assertRaisesRegex(budgets.BudgetError, "did not report 'Parse/100'"):
            budgets.collect_benchmarks(document(entry()), self.root / "build")

    def test_a_missing_executable_is_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "no executable 'parser_benchmark'"):
            budgets.collect_benchmarks(document(entry()), self.root / "build")

    @unittest.skipIf(sys.platform == "win32", "fake benchmarks use a POSIX shebang")
    def test_collects_the_gpu_time_counter(self):
        self.fake_benchmark([{"name": "Ambient/height:1080", "run_type": "iteration",
                              "added_gpu_ns": 137750.4}])
        values = budgets.collect_gpu_time(document(gpu_entry()), self.root / "build")
        self.assertEqual(values, {"ambient-gpu": 137750})

    @unittest.skipIf(sys.platform == "win32", "fake benchmarks use a POSIX shebang")
    def test_collects_the_gpu_busy_share(self):
        self.fake_benchmark([{"name": "Playback/height:1080", "run_type": "iteration",
                              "gpu_busy_permille": 6.7}])
        budget = entry(id="playback-gpu", metric="gpu", unit="permille", gate="device",
                       source="gpu-use:parser_benchmark:Playback/height:1080")
        values = budgets.collect_gpu_time(document(budget), self.root / "build")
        self.assertEqual(values, {"playback-gpu": 7})

    @unittest.skipIf(sys.platform == "win32", "fake benchmarks use a POSIX shebang")
    def test_a_gpu_time_run_without_a_result_is_an_error(self):
        self.fake_benchmark([{"name": "Ambient/height:1080", "run_type": "iteration",
                              "error_occurred": True, "error_message": "no Metal device"}])
        with self.assertRaisesRegex(budgets.BudgetError, "no Metal device"):
            budgets.collect_gpu_time(document(gpu_entry()), self.root / "build")
        self.fake_benchmark([{"name": "Ambient/height:1080", "run_type": "iteration"}])
        with self.assertRaisesRegex(budgets.BudgetError, "did not report added_gpu_ns"):
            budgets.collect_gpu_time(document(gpu_entry()), self.root / "build")

    def test_collects_file_sizes(self):
        (self.build / "tool").write_bytes(b"x" * 1234)
        item = entry(id="size-tool", metric="package-size", unit="bytes",
                     source="file-size:test/tool", baseline=1000, limit=2000)
        self.assertEqual(budgets.collect_file_sizes(document(item), self.root / "build"),
                         {"size-tool": 1234})

    def test_a_missing_file_is_an_error(self):
        item = entry(id="size-tool", source="file-size:test/absent")
        with self.assertRaisesRegex(budgets.BudgetError, "does not exist"):
            budgets.collect_file_sizes(document(item), self.root / "build")


def instruction_entry(**overrides):
    return entry(**{"id": "instructions-parse", "metric": "parser-instructions", "unit": "count",
                    "gate": "ci", "source": "callgrind:parser_benchmark:Parse/100",
                    "enforced_by": "check.mjs", "baseline": 1000, "limit": 1100, **overrides})


@unittest.skipIf(sys.platform == "win32", "fake tools use a POSIX shebang")
class CollectInstructionsTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.build = self.root / "build"
        self.build.mkdir()
        self.benchmark = self.script("parser_benchmark", "")

    def script(self, name, body):
        path = self.build / name
        path.write_text(f"#!{sys.executable}\n{body}", encoding="utf-8")
        path.chmod(path.stat().st_mode | stat.S_IXUSR)
        return path

    def fake_valgrind(self, setup=500000, each=1000, ran="iterations", status=0, totals=1):
        return self.script("valgrind", f"""import json, re, sys
options = dict(argument.lstrip("-").split("=", 1) for argument in sys.argv[1:] if "=" in argument)
iterations = int(options["benchmark_min_time"].rstrip("x"))
name = options["benchmark_filter"].strip("^$").replace("\\\\", "")
count = {setup} + iterations * {each}
if "--trace-children=yes" not in sys.argv:
    open(options["callgrind-out-file"], "w").close()
    print(json.dumps({{"benchmarks": [{{"name": name, "iterations": iterations}}]}}))
    sys.exit(0)
with open(options["callgrind-out-file"], "w") as profile:
    profile.write("events: Ir\\nsummary: 1\\n" + f"totals: {{count}}\\n" * {totals})
print(json.dumps({{"benchmarks": [{{"name": name, "iterations": {ran}}}]}}))
sys.exit({status})
""")

    def collect(self, valgrind):
        def runner(executable, name, iterations):
            return instruction_count.run_callgrind(executable, name, iterations, valgrind)

        return budgets.collect_instructions(document(instruction_entry()), self.build, runner)

    def test_setup_and_warm_up_cancel_out(self):
        self.assertEqual(self.collect(self.fake_valgrind()), {"instructions-parse": 1000})

    def test_a_seeded_regression_in_the_parser_fails_the_check(self):
        item = instruction_entry()
        for each, expected in ((item["limit"], []), (item["limit"] + 1, ["instructions-parse"])):
            values = self.collect(self.fake_valgrind(each=each))
            failures = budgets.compare(document(item), values, ("ci",))
            self.assertEqual([failure.partition(":")[0] for failure in failures], expected)

    def test_a_different_iteration_count_is_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "expected one successful run of 1 iter"):
            self.collect(self.fake_valgrind(ran="iterations + 1"))

    def test_a_failing_run_is_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "failed under Callgrind with status 3"):
            self.collect(self.fake_valgrind(status=3))

    def test_output_without_one_total_is_an_error(self):
        for totals in (0, 2):
            with self.assertRaisesRegex(budgets.BudgetError, f"has {totals} totals lines"):
                self.collect(self.fake_valgrind(totals=totals))

    def test_counts_that_do_not_grow_are_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "did not execute more instructions"):
            self.collect(self.fake_valgrind(each=0))

    def test_a_missing_valgrind_is_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "cannot run"):
            self.collect(self.build / "absent")


class CollectFirstFrameTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.build = self.root / "build"
        (self.root / "clip.mp4").write_bytes(b"x")
        (self.build / "antumbra" / "apps" / "lux-cli").mkdir(parents=True)
        self.counter = self.root / "counter"
        self.counter.write_text("0", encoding="utf-8")

    def fake_cli(self, offsets_ms, presented=True, status=0):
        script = self.build / budgets.CLI_EXECUTABLE
        offsets_ns = [int(value * 1_000_000) for value in offsets_ms]
        script.write_text(
            f"#!{sys.executable}\n"
            "import json, sys\n"
            f"counter = {str(self.counter)!r}\n"
            f"offsets = {offsets_ns!r}\n"
            f"presented = {presented!r}\n"
            "count = int(open(counter).read())\n"
            "open(counter, 'w').write(str(count + 1))\n"
            "out = sys.argv[sys.argv.index('--evidence') + 1]\n"
            "records = [{'t': 1000, 'kind': 'media_event', 'event': 'emptied'},\n"
            "           {'t': 5000, 'kind': 'media_event', 'event': 'loadstart'},\n"
            "           {'t': 6000, 'kind': 'port_attached'}]\n"
            "if presented:\n"
            "    records.append({'t': 5000 + offsets[count], 'kind': 'video_presented'})\n"
            "open(out, 'w').write(''.join(json.dumps(r) + '\\n' for r in records))\n"
            f"sys.exit({status})\n", encoding="utf-8")
        script.chmod(script.stat().st_mode | stat.S_IXUSR)

    @staticmethod
    def budgets(*modes):
        return document(*[
            entry(id=f"ttff-{mode}", metric="ttff", unit="ms", baseline=10, limit=100,
                  source=f"first-frame:{mode}:clip.mp4") for mode in modes])

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_the_first_run_is_cold_and_the_median_of_the_rest_is_warm(self):
        self.fake_cli([40, 20, 90, 22, 21, 23])
        values = budgets.collect_first_frame(self.budgets("cold", "warm"), self.build,
                                             root=self.root, warm_runs=5)
        self.assertEqual(values, {"ttff-cold": 40, "ttff-warm": 22})

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_only_the_requested_modes_are_reported(self):
        self.fake_cli([40, 20, 24])
        values = budgets.collect_first_frame(self.budgets("warm"), self.build,
                                             root=self.root, warm_runs=2)
        self.assertEqual(values, {"ttff-warm": 22})

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_a_sub_millisecond_start_rounds_up_to_one_millisecond(self):
        self.fake_cli([0.1, 0.1])
        values = budgets.collect_first_frame(self.budgets("cold"), self.build,
                                             root=self.root, warm_runs=1)
        self.assertEqual(values, {"ttff-cold": 1})

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_a_run_without_a_presented_frame_is_an_error(self):
        self.fake_cli([1, 1], presented=False)
        with self.assertRaisesRegex(budgets.BudgetError, "no video_presented record"):
            budgets.collect_first_frame(self.budgets("cold"), self.build, root=self.root,
                                        warm_runs=1)

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_a_failing_player_is_an_error(self):
        self.fake_cli([1, 1], status=3)
        with self.assertRaisesRegex(budgets.BudgetError, "lux-cli failed"):
            budgets.collect_first_frame(self.budgets("cold"), self.build, root=self.root,
                                        warm_runs=1)

    def test_a_missing_player_is_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "does not exist"):
            budgets.collect_first_frame(self.budgets("cold"), self.build, root=self.root)

    def test_a_document_without_first_frame_budgets_needs_no_player(self):
        self.assertEqual(budgets.collect_first_frame(document(entry()), self.build), {})

    @staticmethod
    def live_budgets(*modes):
        return document(*[
            entry(id=f"live-{mode}", metric="ttff", unit="ms", baseline=10, limit=100,
                  source=f"live-first-frame:{mode}") for mode in modes])

    def origin(self, events):
        @contextlib.contextmanager
        def opener():
            events.append("start")
            try:
                yield "http://127.0.0.1:1/live.m3u8"
            finally:
                events.append("stop")
        return opener

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_every_live_launch_plays_one_origin_under_the_scenario(self):
        self.fake_cli([70, 30, 90, 32, 31, 33])
        events = []
        with mock.patch.object(budgets.subprocess, "run", wraps=subprocess.run) as run:
            values = budgets.collect_live_first_frame(
                self.live_budgets("cold", "warm"), self.build, warm_runs=5,
                origin=self.origin(events))
        self.assertEqual(values, {"live-cold": 70, "live-warm": 32})
        self.assertEqual(events, ["start", "stop"])
        self.assertEqual(run.call_count, 6)
        for call in run.call_args_list:
            command = call.args[0]
            self.assertEqual(command[-1], "http://127.0.0.1:1/live.m3u8")
            self.assertEqual(command[-3], "--scenario")

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_a_failing_live_player_stops_the_origin(self):
        self.fake_cli([1, 1], status=3)
        events = []
        with self.assertRaisesRegex(budgets.BudgetError, "lux-cli failed"):
            budgets.collect_live_first_frame(
                self.live_budgets("cold"), self.build, warm_runs=1, origin=self.origin(events))
        self.assertEqual(events, ["start", "stop"])

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_a_player_that_never_finishes_is_an_error(self):
        self.fake_cli([1])
        expired = subprocess.TimeoutExpired("lux-cli", budgets.FIRST_FRAME_TIMEOUT_S)
        with mock.patch.object(budgets.subprocess, "run", side_effect=expired):
            with self.assertRaisesRegex(budgets.BudgetError, "did not finish"):
                budgets.collect_live_first_frame(
                    self.live_budgets("cold"), self.build, warm_runs=1, origin=self.origin([]))

    @unittest.skipIf(sys.platform == "win32", "fake players use a POSIX shebang")
    def test_a_broken_live_origin_is_an_error(self):
        self.fake_cli([1])

        def opener(logs):
            raise live_start.CheckFailed("no segments")

        with self.assertRaisesRegex(budgets.BudgetError, "origin failed: no segments"):
            budgets.collect_live_first_frame(
                self.live_budgets("cold"), self.build,
                origin=functools.partial(live_start.origin, opener))

    def test_a_document_without_live_budgets_needs_no_player(self):
        self.assertEqual(budgets.collect_live_first_frame(document(entry()), self.build), {})

    def test_the_live_scenario_plays_and_then_quits(self):
        scenario = json.loads(live_start.write_scenario(self.root).read_text(encoding="utf-8"))
        self.assertEqual(scenario["schema"], 1)
        self.assertEqual([step["do"] for step in scenario["steps"]], ["play", "play", "quit"])
        self.assertEqual(scenario["steps"][1]["after"], {"event": "playing"})


class CollectPlaybackProfilesTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.build = self.root / "build"
        (self.build / "antumbra" / "apps" / "lux-cli").mkdir(parents=True)
        self.fixtures = self.root / "fixtures"
        self.fixtures.mkdir()
        for profile in playback_profile.PROFILES:
            (self.fixtures / playback_profile.fixture_name(profile)).write_bytes(b"x")
        self.runs = []

    def runner(self, executable, fixture):
        self.runs.append((Path(executable), Path(fixture).name))
        count = len(self.runs)
        usage = type("Usage", (), {"ru_utime": 3.0 * count, "ru_stime": 1.0, "ru_maxrss": 1000})()
        return {"elapsed": 20.0, "usage": usage,
                "samples": [(10.0, 4096 * count), (15.0, 8192 * count)],
                "stats": {"dropped_frames": str(count), "duration_seconds": "20.0"}}

    @staticmethod
    def budgets(*sources):
        metrics = {"dropped-frames": "count", "cpu": "percent", "memory": "bytes",
                   "peak-memory": "bytes"}
        return document(*[
            entry(id=f"{source.replace(':', '-')}", metric=source.split(":")[1],
                  unit=metrics[source.split(":")[1]], baseline=1, limit=10,
                  source=f"playback-profile:{source}") for source in sources])

    def collect(self, *sources, runs=1):
        (self.build / budgets.CLI_EXECUTABLE).write_text("", encoding="utf-8")
        return budgets.collect_playback_profiles(
            self.budgets(*sources), self.build, self.fixtures, runs, runner=self.runner)

    def test_each_requested_measure_is_reported_for_its_profile(self):
        values = self.collect("1080p60:cpu", "1080p60:dropped-frames", "2160p30:peak-memory")
        self.assertEqual(values["1080p60-cpu"], 20)
        self.assertEqual(values["1080p60-dropped-frames"], 3)
        self.assertEqual(values["2160p30-peak-memory"], playback_profile.peak_resident_bytes(
            type("Usage", (), {"ru_maxrss": 1000})()))
        self.assertEqual([name for _, name in self.runs],
                         ["profile-1080p60.mp4", "profile-2160p30.mp4"])

    def test_the_median_of_the_runs_is_reported(self):
        values = self.collect("1080p60:cpu", runs=3)
        self.assertEqual(values, {"1080p60-cpu": 35})
        self.assertEqual(len(self.runs), 3)

    def test_a_missing_player_is_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "does not exist"):
            budgets.collect_playback_profiles(self.budgets("1080p60:cpu"), self.build,
                                              self.fixtures, 1, runner=self.runner)

    def test_a_profile_error_becomes_a_budget_error(self):
        (self.build / budgets.CLI_EXECUTABLE).write_text("", encoding="utf-8")

        def failing(executable, fixture):
            raise playback_profile.ProfileError("lux-cli failed")

        with self.assertRaisesRegex(budgets.BudgetError, "lux-cli failed"):
            budgets.collect_playback_profiles(self.budgets("1080p60:cpu"), self.build,
                                              self.fixtures, 1, runner=failing)

    def test_a_document_without_profile_budgets_needs_no_player(self):
        self.assertEqual(budgets.collect_playback_profiles(document(entry()), self.build), {})


class CollectSeekLatencyTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.build = self.root / "build"
        (self.build / "antumbra" / "apps" / "lux-cli").mkdir(parents=True)
        self.fixtures = self.root / "fixtures"
        self.fixtures.mkdir()
        for profile in playback_profile.PROFILES:
            (self.fixtures / playback_profile.fixture_name(profile)).write_bytes(b"x")
        self.runs = []

    def runner(self, executable, fixture, profile):
        self.runs.append((Path(executable), Path(fixture).name, profile))
        count = len(self.runs)
        return {"seek_count": str(seek_latency.SEEK_COUNT),
                "average_seek_latency_ms": str(10.4 * count),
                "max_seek_latency_ms": str(20.6 * count)}

    @staticmethod
    def budgets(*sources):
        return document(*[
            entry(id=source.replace(":", "-"), metric="seek-latency", unit="ms", baseline=1,
                  limit=10, source=f"seek-latency:{source}") for source in sources])

    def collect(self, *sources, runs=1, runner=None):
        (self.build / budgets.CLI_EXECUTABLE).write_text("", encoding="utf-8")
        return budgets.collect_seek_latency(
            self.budgets(*sources), self.build, self.fixtures, runs, runner=runner or self.runner)

    def test_each_requested_statistic_is_rounded_for_its_profile(self):
        values = self.collect("1080p60:average", "1080p60:max", "2160p30:average")
        self.assertEqual(values, {"1080p60-average": 10, "1080p60-max": 21, "2160p30-average": 21})
        self.assertEqual([name for _, name, _ in self.runs],
                         ["profile-1080p60.mp4", "profile-2160p30.mp4"])
        self.assertEqual([profile for _, _, profile in self.runs], ["1080p60", "2160p30"])

    def test_the_median_of_the_runs_is_reported(self):
        self.assertEqual(self.collect("1080p60:average", runs=3), {"1080p60-average": 21})
        self.assertEqual(len(self.runs), 3)

    def test_a_latency_below_a_millisecond_is_reported_as_one(self):
        def instant(executable, fixture, profile):
            return {"seek_count": str(seek_latency.SEEK_COUNT),
                    "average_seek_latency_ms": "0.2", "max_seek_latency_ms": "0.4"}

        self.assertEqual(self.collect("1080p60:average", runner=instant), {"1080p60-average": 1})

    def test_a_missing_player_is_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "does not exist"):
            budgets.collect_seek_latency(self.budgets("1080p60:average"), self.build,
                                         self.fixtures, 1, runner=self.runner)

    def test_a_seek_error_becomes_a_budget_error(self):
        def incomplete(executable, fixture, profile):
            return {"seek_count": "3", "average_seek_latency_ms": "1", "max_seek_latency_ms": "1"}

        with self.assertRaisesRegex(budgets.BudgetError, "3 seeks"):
            self.collect("1080p60:average", runner=incomplete)

    def test_a_document_without_seek_budgets_needs_no_player(self):
        self.assertEqual(budgets.collect_seek_latency(document(entry()), self.build), {})


class CollectRebufferTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.build = self.root / "build"
        (self.build / "antumbra" / "apps" / "lux-cli").mkdir(parents=True)
        self.fixtures = self.root / "fixtures"
        self.fixtures.mkdir()
        for profile in playback_profile.PROFILES:
            (self.fixtures / playback_profile.fixture_name(profile)).write_bytes(b"x")
        self.runs = []

    def runner(self, executable, fixture, profile, link_percent):
        self.runs.append((Path(executable), Path(fixture).name, profile, link_percent))
        return {"average_stalled_time_percentage": str(10.4 * len(self.runs)),
                "average_playback_stalled_count": "2", "duration_seconds": "20.000",
                "timeupdate_last_seconds": "20.000"}

    @staticmethod
    def budgets(*sources):
        return document(*[
            entry(id=source.replace(":", "-"), metric="rebuffer-ratio", unit="permille", baseline=1,
                  limit=10, source=f"rebuffer:{source}") for source in sources])

    def collect(self, *sources, runs=1, runner=None):
        (self.build / budgets.CLI_EXECUTABLE).write_text("", encoding="utf-8")
        return budgets.collect_rebuffer(
            self.budgets(*sources), self.build, self.fixtures, runs, runner=runner or self.runner)

    def test_each_request_is_run_at_its_link_rate_and_reported_in_permille(self):
        values = self.collect("1080p60:80", "1080p60:60", "2160p30:80")
        self.assertEqual(values, {"1080p60-60": 104, "1080p60-80": 208, "2160p30-80": 312})
        self.assertEqual([run[1:] for run in self.runs],
                         [("profile-1080p60.mp4", "1080p60", 60), ("profile-1080p60.mp4", "1080p60", 80),
                          ("profile-2160p30.mp4", "2160p30", 80)])

    def test_the_median_of_the_runs_is_reported(self):
        self.assertEqual(self.collect("1080p60:80", runs=3), {"1080p60-80": 208})
        self.assertEqual(len(self.runs), 3)

    def test_a_ratio_below_a_permille_is_reported_as_one(self):
        def nearly_none(executable, fixture, profile, link_percent):
            return {"average_stalled_time_percentage": "0.01", "average_playback_stalled_count": "1",
                    "duration_seconds": "20.000", "timeupdate_last_seconds": "20.000"}

        self.assertEqual(self.collect("1080p60:80", runner=nearly_none), {"1080p60-80": 1})

    def test_a_missing_player_is_an_error(self):
        with self.assertRaisesRegex(budgets.BudgetError, "does not exist"):
            budgets.collect_rebuffer(self.budgets("1080p60:80"), self.build, self.fixtures, 1,
                                     runner=self.runner)

    def test_a_rebuffer_error_becomes_a_budget_error(self):
        def unshaped(executable, fixture, profile, link_percent):
            return {"average_stalled_time_percentage": "0", "average_playback_stalled_count": "0",
                    "duration_seconds": "20.000", "timeupdate_last_seconds": "20.000"}

        with self.assertRaisesRegex(budgets.BudgetError, "never stalled"):
            self.collect("1080p60:80", runner=unshaped)

    def test_a_document_without_rebuffer_budgets_needs_no_player(self):
        self.assertEqual(budgets.collect_rebuffer(document(entry()), self.build), {})


class CommandLineTest(unittest.TestCase):
    def run_main(self, *arguments):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = budgets.main(list(arguments))
        return code, out.getvalue(), err.getvalue()

    def test_validate_prints_a_summary_for_the_checked_in_file(self):
        code, out, _ = self.run_main("validate")
        self.assertEqual(code, 0)
        self.assertIn("| desktop |", out)

    def test_check_exits_one_for_a_regression_and_zero_otherwise(self):
        with tempfile.TemporaryDirectory() as directory:
            results = Path(directory) / "values.json"
            gated = budgets.gated(budgets.load_budgets(budgets.DEFAULT_BUDGETS), ("device",))
            budgets.write_values(results, {item["id"]: item["baseline"] for item in gated})
            self.assertEqual(self.run_main("check", "--gate", "device", "--results", str(results))[0], 0)
            values = budgets.read_values(results)
            values[gated[0]["id"]] = gated[0]["limit"] + 1
            budgets.write_values(results, values)
            code, _, err = self.run_main("check", "--gate", "device", "--results", str(results))
            self.assertEqual(code, 1)
            self.assertIn(gated[0]["id"], err)

    def test_check_rejects_a_malformed_results_file(self):
        with tempfile.TemporaryDirectory() as directory:
            results = Path(directory) / "values.json"
            results.write_text("[]", encoding="utf-8")
            self.assertEqual(self.run_main("check", "--results", str(results))[0], 2)

    def test_check_benchmark_reports_the_median_and_enforces_its_limit(self):
        name = "MorphTwelveIcons"
        budget_id = "bench-theme-animation-morph"
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "measurement.json"
            arguments = ("check-benchmark", budget_id, "--build-dir", directory,
                         "--output", str(output))
            for median, expected_code in ((500000, 0), (500001, 1)):
                with self.subTest(median=median), mock.patch.object(budgets, "run_benchmark") as run:
                    run.return_value = {"benchmarks": [
                        {"name": name, "run_type": "iteration", "cpu_time": value, "time_unit": "ns"}
                        for value in (400000, median, 900000)
                    ]}
                    code, out, err = self.run_main(*arguments)
                    self.assertEqual(code, expected_code)
                    self.assertIn(str(median), out if code == 0 else err)
                    self.assertEqual(budgets.read_values(output), {budget_id: median})
                    run.assert_called_once()
                    self.assertEqual(run.call_args.args[1], "theme_animation_benchmark")
                    self.assertEqual(list(run.call_args.args[2]), [name])

    def test_check_benchmark_rejects_a_non_benchmark_budget(self):
        code, _, err = self.run_main("check-benchmark", "size-web-npm-tarball",
                                     "--build-dir", "unused", "--output", "unused.json")
        self.assertEqual(code, 2)
        self.assertIn("no measured benchmark budget with a limit", err)

    def test_artifact_size_checks_the_web_sdk_tarball(self):
        self.assert_artifact_size_budget("size-web-npm-tarball", "lux.cat-player-1.2.3.tgz")

    def test_artifact_size_checks_the_xcframework_archive(self):
        self.assert_artifact_size_budget("size-apple-xcframework", "Lux.xcframework.zip")

    def test_artifact_size_checks_the_android_core_aar(self):
        self.assert_artifact_size_budget("size-android-aar", "lux-core-release.aar")

    def test_install_size_budget_fails_one_byte_over_its_limit(self):
        document = budgets.load_budgets(budgets.DEFAULT_BUDGETS)
        entry = next(item for item in document["budgets"]
                     if item["id"] == "size-desktop-install-linux")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            prefix = root / "prefix"
            prefix.mkdir()
            library = prefix / "liblux.a"
            results = root / "linux-install-size.json"
            measure = ("measure-install-size", str(prefix), "--output", str(results))
            command = ("check", "--gate", "ci", "--source", "install-size",
                       "--results", str(results))
            with library.open("wb") as installed:
                installed.truncate(entry["limit"])
            self.assertEqual(self.run_main(*measure)[0], 0)
            code, output, _ = self.run_main(*command)
            self.assertEqual(code, 0)
            self.assertIn("1 budgets within their limits", output)
            with library.open("ab") as installed:
                installed.write(b"\0")
            self.assertEqual(self.run_main(*measure)[0], 0)
            code, _, error = self.run_main(*command)
            self.assertEqual(code, 1)
            self.assertIn(f"{entry['id']}: {entry['limit'] + 1} bytes exceeds", error)
            budgets.write_values(results, {})
            code, _, error = self.run_main(*command)
            self.assertEqual(code, 1)
            self.assertIn(entry["id"], error)

    def test_measures_only_regular_files_in_the_install_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            prefix = root / "prefix"
            library = prefix / "lib" / "liblux.a"
            header = prefix / "include" / "lux.h"
            library.parent.mkdir(parents=True)
            header.parent.mkdir()
            library.write_bytes(b"library")
            header.write_bytes(b"header")
            library.with_suffix(".link").symlink_to(library)
            (prefix / "include-link").symlink_to(header.parent, target_is_directory=True)
            (prefix / "broken-link").symlink_to(prefix / "absent")
            (root / "uninstalled").write_bytes(b"outside the install")
            output = root / "values.json"
            code, message, _ = self.run_main("measure-install-size", str(prefix),
                                             "--output", str(output))
            self.assertEqual(code, 0)
            self.assertIn("size-desktop-install-linux: 13 bytes", message)
            self.assertEqual(budgets.read_values(output), {"size-desktop-install-linux": 13})

    def test_rejects_a_missing_or_empty_install_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            prefix = root / "prefix"
            output = root / "values.json"
            command = ("measure-install-size", str(prefix), "--output", str(output))
            self.assertEqual(self.run_main(*command)[0], 2)
            prefix.mkdir()
            code, _, error = self.run_main(*command)
            self.assertEqual(code, 2)
            self.assertIn("install tree has no file content", error)
            self.assertFalse(output.exists())

    def assert_artifact_size_budget(self, identifier, filename):
        document = budgets.load_budgets(budgets.DEFAULT_BUDGETS)
        entry = next(item for item in document["budgets"] if item["id"] == identifier)
        with tempfile.TemporaryDirectory() as directory:
            artifact = Path(directory) / filename
            command = ("check-artifact-size", identifier, str(artifact))
            self.assertEqual(self.run_main(*command)[0], 2)
            with artifact.open("wb") as package:
                self.assertEqual(self.run_main(*command)[0], 2)
                package.truncate(entry["limit"])
                code, output, _ = self.run_main(*command)
                self.assertEqual(code, 0)
                self.assertIn(f"{identifier}: {entry['limit']} bytes", output)
                package.truncate(entry["limit"] + 1)
                code, _, error = self.run_main(*command)
                self.assertEqual(code, 1)
                self.assertIn(f"{identifier}: {entry['limit'] + 1} bytes exceeds", error)
            for wrong_id in ("missing-budget", "size-lux-cli-macos"):
                code, _, error = self.run_main("check-artifact-size", wrong_id, str(artifact))
                self.assertEqual(code, 2)
                self.assertIn("no measured CI artifact-size budget", error)

    def test_checking_one_source_requires_every_one_of_its_measurements(self):
        document = budgets.load_budgets(budgets.DEFAULT_BUDGETS)
        counted = [item for item in document["budgets"]
                   if item.get("source", "").startswith("callgrind:")]
        self.assertEqual(len(counted), 11)
        with tempfile.TemporaryDirectory() as directory:
            results = Path(directory) / "results.json"
            command = ("check", "--gate", "ci", "--source", "callgrind", "--results", str(results))
            values = {item["id"]: item["limit"] for item in counted}
            budgets.write_values(results, values)
            code, output, _ = self.run_main(*command)
            self.assertEqual(code, 0)
            self.assertIn("11 budgets within their limits", output)
            for item in counted:
                budgets.write_values(results, {**values, item["id"]: item["limit"] + 1})
                code, _, error = self.run_main(*command)
                self.assertEqual(code, 1)
                self.assertIn(f"{item['id']}: {item['limit'] + 1} count exceeds", error)
                budgets.write_values(results, {key: value for key, value in values.items()
                                               if key != item["id"]})
                code, _, error = self.run_main(*command)
                self.assertEqual(code, 1)
                self.assertIn(f"{item['id']}: no measurement", error)
            code, _, error = self.run_main("check", "--gate", "device", "--source", "callgrind",
                                           "--results", str(results))
            self.assertEqual(code, 2)
            self.assertIn("no device budget has a callgrind source", error)

    def test_a_broken_budgets_file_is_reported(self):
        with tempfile.TemporaryDirectory() as directory:
            broken = Path(directory) / "budgets.yaml"
            broken.write_text("schema: 2\nbudgets: []\n", encoding="utf-8")
            self.assertEqual(self.run_main("--budgets", str(broken), "validate")[0], 1)


if __name__ == "__main__":
    unittest.main()
