import contextlib
import datetime
import io
import json
import os
import pathlib
import re
import subprocess
import unittest
import urllib.parse
from unittest import mock

import yaml

import main_health

ROOT = pathlib.Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github/workflows"
REPOSITORY = "owner/lux"
NOW = datetime.datetime(2026, 12, 16, 19, 5, tzinfo=datetime.timezone.utc)

CTEST_LOG = "\n".join([
    "2026-12-15T18:15:47.6500000Z 99% tests passed, 2 tests failed out of 6000",
    "2026-12-15T18:15:47.6500381Z The following tests FAILED:",
    "2026-12-15T18:15:47.6500790Z \t5449 - umbra_manifest_unittests.HlsTest.Merge (Failed) unit",
    "2026-12-15T18:15:47.6501361Z \t6797 - umbra_player_unittests.TextTest.Evict (Timeout)",
    "2026-12-15T18:15:47.7340362Z Errors while running CTest",
    "2026-12-15T18:15:47.7340362Z \t1234 - not_a_failure.Listed (Failed)",
])

GTEST_LOG = "\n".join([
    "[  FAILED  ] HlsTest.Merge (78 ms)",
    "[  FAILED  ] 2 tests, listed below:",
    "[  FAILED  ] HlsTest.Merge",
    "[  FAILED  ] Suite/Typed.Case/3, where GetParam() = 3",
    "\x1b[31m[  FAILED  ] Other.Case\x1b[0m",
])


def completed(stdout="", returncode=0):
    return subprocess.CompletedProcess([], returncode, stdout=stdout, stderr="")


def lines(items):
    return "\n".join(json.dumps(item) for item in items)


def workflow(identifier, name, path=None, state="active"):
    return {"id": identifier, "name": name, "state": state,
            "path": path or f".github/workflows/{name.lower().replace(' ', '-')}.yml"}


def run(identifier, conclusion, sha="0123456789abcdef"):
    return {"id": identifier, "html_url": f"https://example.test/runs/{identifier}",
            "head_sha": sha, "conclusion": conclusion}


class FakeGitHub:
    def __init__(self, workflows, runs, jobs=None, logs=None, alerts=None, issues=None):
        self.workflows = workflows
        self.runs = runs
        self.jobs = jobs or {}
        self.logs = logs or {}
        self.alerts = {"code-scanning": [], "dependabot": []}
        self.alerts.update(alerts or {})
        self.issues = issues or []
        self.calls = []

    def __call__(self, arguments, input_text=None, check=True):
        self.calls.append((arguments, input_text))
        if arguments[0] == "api":
            return self.api(arguments)
        if arguments[:2] == ["issue", "list"]:
            return completed(json.dumps(self.issues))
        return completed()

    def api(self, arguments):
        path = next(item for item in arguments[1:] if item.startswith("repos/"))
        route, _, query = path.partition("?")
        parameters = urllib.parse.parse_qs(query)
        parts = route.split("/")
        if route.endswith("/actions/workflows"):
            return completed(lines(self.workflows))
        if route.endswith("/runs") and "workflows" in parts:
            identifier = int(parts[parts.index("workflows") + 1])
            assert parameters["branch"] == ["main"]
            assert parameters["status"] == ["completed"]
            assert parameters["exclude_pull_requests"] == ["true"]
            page = int(parameters["page"][0])
            per_page = int(parameters["per_page"][0])
            start = (page - 1) * per_page
            return completed(lines(self.runs.get(identifier, [])[start:start + per_page]))
        if route.endswith("/jobs") and "runs" in parts:
            return completed(lines(self.jobs.get(int(parts[parts.index("runs") + 1]), [])))
        if route.endswith("/logs"):
            log = self.logs.get(int(parts[parts.index("jobs") + 1]))
            return completed(log or "", 0 if log is not None else 1)
        if route.endswith("/alerts"):
            kind = parts[-2]
            if self.alerts[kind] is None:
                return completed("", 1)
            return completed("\n".join(str(number) for number in self.alerts[kind]))
        raise AssertionError(arguments)

    def commands(self, *prefix):
        return [call for call in self.calls if call[0][:len(prefix)] == list(prefix)]


def issue(number=7, state="OPEN", body="Notes\n"):
    return {"number": number, "title": "Tracking", "state": state, "body": body}


class ParseFailedTestsTest(unittest.TestCase):
    def test_reads_the_ctest_summary_and_stops_at_its_end(self):
        self.assertEqual(
            main_health.parse_failed_tests(CTEST_LOG),
            ["umbra_manifest_unittests.HlsTest.Merge (Failed)",
             "umbra_player_unittests.TextTest.Evict (Timeout)"])

    def test_falls_back_to_googletest_failures_without_duplicates(self):
        self.assertEqual(
            main_health.parse_failed_tests(GTEST_LOG),
            ["HlsTest.Merge (Failed)", "Suite/Typed.Case/3 (Failed)", "Other.Case (Failed)"])

    def test_prefers_ctest_names_when_both_are_present(self):
        self.assertEqual(
            main_health.parse_failed_tests(GTEST_LOG + "\n" + CTEST_LOG),
            ["umbra_manifest_unittests.HlsTest.Merge (Failed)",
             "umbra_player_unittests.TextTest.Evict (Timeout)"])

    def test_a_log_without_failures_has_no_tests(self):
        self.assertEqual(main_health.parse_failed_tests("all good\n100% tests passed"), [])


class LatestDecidedRunTest(unittest.TestCase):
    def test_skips_cancelled_and_other_outcomes(self):
        runs = [run(1, "cancelled"), run(2, "skipped"), run(3, None), run(4, "failure"),
                run(5, "success")]
        self.assertEqual(main_health.latest_decided_run(runs)["id"], 4)

    def test_a_timeout_counts_as_a_failure(self):
        self.assertEqual(main_health.latest_decided_run([run(1, "timed_out")])["id"], 1)

    def test_nothing_decided_returns_none(self):
        self.assertIsNone(main_health.latest_decided_run([run(1, "cancelled")]))
        self.assertIsNone(main_health.latest_decided_run([]))


class CollectTest(unittest.TestCase):
    def github(self, **overrides):
        arguments = {
            "workflows": [
                workflow(1, "CI"),
                workflow(2, "CodeQL"),
                workflow(3, "Disabled", state="disabled_manually"),
                workflow(4, "Dynamic", path="dynamic/github-code-scanning/codeql"),
                workflow(5, "Main health", path=main_health.SELF_PATH),
                workflow(6, "Nightly"),
            ],
            "runs": {
                1: [run(10, "cancelled"), run(11, "failure", "abcdef0123456789"), run(12, "success")],
                2: [run(20, "success")],
                6: [run(60, "cancelled")],
            },
            "jobs": {11: [{"id": 111, "name": "Linux", "conclusion": "failure"},
                          {"id": 112, "name": "macOS", "conclusion": "failure"},
                          {"id": 113, "name": "Lint", "conclusion": "success"},
                          {"id": 114, "name": "Skipped", "conclusion": "skipped"}]},
            "logs": {111: CTEST_LOG, 112: CTEST_LOG},
        }
        arguments.update(overrides)
        return FakeGitHub(**arguments)

    def test_reports_the_latest_decided_run_of_each_active_workflow(self):
        health = main_health.collect(self.github(), REPOSITORY, "main")
        self.assertEqual(health["passing"], ["CodeQL"])
        self.assertEqual([entry["name"] for entry in health["failing"]], ["CI"])
        entry = health["failing"][0]
        self.assertEqual(entry["run"]["id"], 11)
        self.assertEqual(entry["jobs"], ["Linux", "macOS"])
        self.assertEqual(entry["tests"], ["umbra_manifest_unittests.HlsTest.Merge (Failed)",
                                          "umbra_player_unittests.TextTest.Evict (Timeout)"])

    def test_ignores_disabled_dynamic_and_the_health_workflow_itself(self):
        github = self.github()
        main_health.collect(github, REPOSITORY, "main")
        requested = [call[0][1] for call in github.calls if "/workflows/" in call[0][1]]
        self.assertEqual(sorted(path.split("/")[5] for path in requested), ["1", "2", "6"])

    def test_reports_a_pages_failure_after_a_full_page_of_cancelled_runs(self):
        cancelled = [run(identifier, "cancelled")
                     for identifier in range(100, 100 + main_health.RUNS_PER_WORKFLOW)]
        github = self.github(
            workflows=[workflow(1, "Pages")],
            runs={1: [*cancelled, run(11, "failure"), run(10, "success")]})
        health = main_health.collect(github, REPOSITORY, "main")
        self.assertEqual(health["passing"], [])
        self.assertEqual([entry["run"]["id"] for entry in health["failing"]], [11])

    def test_a_log_that_cannot_be_read_still_lists_the_job(self):
        health = main_health.collect(self.github(logs={}), REPOSITORY, "main")
        self.assertEqual(health["failing"][0]["jobs"], ["Linux", "macOS"])
        self.assertEqual(health["failing"][0]["tests"], [])

    def test_counts_alerts_and_keeps_unreadable_ones_unknown(self):
        health = main_health.collect(
            self.github(alerts={"code-scanning": [1, 2, 3], "dependabot": None}),
            REPOSITORY, "main")
        self.assertEqual(health["alerts"], {"Code scanning": 3, "Dependabot": None})

    def test_alerts_are_read_for_the_branch(self):
        github = self.github()
        main_health.collect(github, REPOSITORY, "main")
        paths = [call[0][2] for call in github.calls
                 if call[0][0] == "api" and "/alerts" in call[0][2]]
        self.assertIn("ref=refs%2Fheads%2Fmain", paths[0])
        self.assertNotIn("ref=", paths[1])


class RenderTest(unittest.TestCase):
    def failing_health(self, tests=None):
        return {
            "passing": ["CodeQL", "Pages"],
            "failing": [{"name": "CI", "run": run(11, "failure", "abcdef0123456789"),
                         "jobs": ["Linux", "macOS"], "tests": tests or ["a.b (Failed)"]}],
            "alerts": {"Code scanning": 0, "Dependabot": 2},
        }

    def test_lists_failing_workflows_jobs_tests_and_alerts(self):
        section = main_health.render_section(self.failing_health(), NOW)
        self.assertEqual(section.splitlines(), [
            "<!-- health:start -->",
            "## Current status (automated, 2026-12-16 19:05 UTC)",
            "",
            "- **CI** failed on `abcdef0` ([run 11](https://example.test/runs/11))",
            "  - Linux",
            "  - macOS",
            "  - test: a.b (Failed)",
            "- **Code scanning**: no open alerts",
            "- **Dependabot**: 2 open alerts",
            "",
            "Passing on main: CodeQL, Pages.",
            "<!-- health:end -->",
        ])

    def test_caps_the_listed_tests(self):
        tests = [f"t{index} (Failed)" for index in range(main_health.TESTS_SHOWN + 5)]
        section = main_health.render_section(self.failing_health(tests), NOW)
        self.assertIn("  - and 5 more failing tests", section)
        self.assertNotIn(f"t{main_health.TESTS_SHOWN} (Failed)", section)

    def test_a_single_alert_is_singular_and_unreadable_alerts_say_so(self):
        self.assertEqual(main_health.render_alert("Dependabot", 1), "- **Dependabot**: 1 open alert")
        self.assertIn("could not be read", main_health.render_alert("Dependabot", None))

    def test_a_green_report_has_no_failures(self):
        health = {"passing": ["CI"], "failing": [], "alerts": {"Code scanning": 0}}
        section = main_health.render_section(health, NOW)
        self.assertNotIn("failed", section)
        self.assertIn("Passing on main: CI.", section)

    def test_failing_follows_workflows_and_known_alerts_only(self):
        green = {"passing": [], "failing": [], "alerts": {"a": 0, "b": None}}
        self.assertFalse(main_health.is_failing(green))
        self.assertTrue(main_health.is_failing({**green, "alerts": {"a": 1, "b": None}}))
        self.assertTrue(main_health.is_failing({**green, "failing": [{}]}))


class SectionTest(unittest.TestCase):
    SECTION = "<!-- health:start -->\nnew\n<!-- health:end -->"

    def test_replaces_only_the_marked_section(self):
        body = "Intro\n\n<!-- health:start -->\nold\n<!-- health:end -->\n\nOutro\n"
        self.assertEqual(main_health.replace_section(body, self.SECTION),
                         "Intro\n\n" + self.SECTION + "\n\nOutro\n")

    def test_appends_the_section_when_the_body_has_no_markers(self):
        self.assertEqual(main_health.replace_section("Intro\n", self.SECTION),
                         "Intro\n\n" + self.SECTION + "\n")

    def test_an_empty_body_becomes_the_section(self):
        self.assertEqual(main_health.replace_section(None, self.SECTION), self.SECTION + "\n")

    def test_an_end_marker_before_the_start_marker_is_not_a_section(self):
        body = "<!-- health:end -->\n<!-- health:start -->\n"
        self.assertEqual(main_health.existing_section(body), "")

    def test_the_timestamp_does_not_count_as_a_change(self):
        first = main_health.render_section(
            {"passing": ["CI"], "failing": [], "alerts": {}}, NOW)
        later = main_health.render_section(
            {"passing": ["CI"], "failing": [], "alerts": {}},
            NOW + datetime.timedelta(hours=3))
        self.assertNotEqual(first, later)
        self.assertEqual(main_health.normalise(first), main_health.normalise(later))


class DecideTest(unittest.TestCase):
    def test_every_combination(self):
        cases = [
            (True, None, "create"), (False, None, "none"),
            (True, issue(state="CLOSED"), "reopen"), (True, issue(state="OPEN"), "keep"),
            (False, issue(state="OPEN"), "close"), (False, issue(state="CLOSED"), "keep"),
        ]
        for failing, tracked, expected in cases:
            with self.subTest(failing=failing, state=tracked and tracked["state"]):
                self.assertEqual(main_health.decide(failing, tracked), expected)

    def test_prefers_an_open_issue_then_the_newest(self):
        issues = [issue(3, "CLOSED"), issue(9, "CLOSED"), issue(5, "OPEN"), issue(4, "OPEN")]
        self.assertEqual(main_health.choose_issue(issues)["number"], 5)
        self.assertEqual(main_health.choose_issue(issues[:2])["number"], 9)
        self.assertIsNone(main_health.choose_issue([]))


class UpdateIssueTest(unittest.TestCase):
    FAILING = {"passing": [], "failing": [{"name": "CI", "run": run(11, "failure"),
                                           "jobs": ["Linux"], "tests": []}],
               "alerts": {"Code scanning": 0}}
    GREEN = {"passing": ["CI"], "failing": [], "alerts": {"Code scanning": 0}}

    def update(self, health, tracked, dry_run=False):
        github = FakeGitHub([], {}, issues=[tracked] if tracked else [])
        action, section = main_health.update_issue(github, REPOSITORY, health, NOW, dry_run)
        return github, action, section

    def test_creates_the_labelled_issue_when_main_fails_and_none_exists(self):
        github, action, section = self.update(self.FAILING, None)
        self.assertEqual(action, "create")
        create = github.commands("issue", "create")[0]
        self.assertIn(main_health.LABEL, create[0])
        self.assertEqual(create[1], section + "\n")
        self.assertEqual(len(github.commands("label", "create")), 1)

    def test_does_nothing_when_green_and_no_issue_exists(self):
        github, action, _ = self.update(self.GREEN, None)
        self.assertEqual(action, "none")
        self.assertEqual(github.commands("issue", "create"), [])

    def test_a_failure_updates_the_section_and_keeps_the_open_issue(self):
        tracked = issue(body="Intro\n\n<!-- health:start -->\nold\n<!-- health:end -->\n")
        github, action, section = self.update(self.FAILING, tracked)
        self.assertEqual(action, "keep")
        edit = github.commands("issue", "edit")[0]
        self.assertEqual(edit[1], "Intro\n\n" + section + "\n")
        self.assertEqual(github.commands("issue", "close"), [])

    def test_an_unchanged_report_edits_nothing(self):
        section = main_health.render_section(self.FAILING, NOW - datetime.timedelta(hours=5))
        github, action, _ = self.update(self.FAILING, issue(body=section + "\n"))
        self.assertEqual(action, "keep")
        self.assertEqual(github.commands("issue", "edit"), [])

    def test_green_closes_the_open_issue_with_a_comment(self):
        github, action, _ = self.update(self.GREEN, issue(body="Intro\n"))
        self.assertEqual(action, "close")
        close = github.commands("issue", "close")[0][0]
        self.assertIn("completed", close)
        self.assertIn("so this issue is closed", close[close.index("--comment") + 1])
        self.assertEqual(len(github.commands("issue", "edit")), 1)

    def test_a_failure_reopens_a_closed_issue(self):
        github, action, _ = self.update(self.FAILING, issue(state="CLOSED"))
        self.assertEqual(action, "reopen")
        reopen = github.commands("issue", "reopen")[0][0]
        self.assertIn("Main is failing again.", reopen[reopen.index("--comment") + 1])

    def test_a_closed_issue_stays_closed_while_green_and_unchanged(self):
        section = main_health.render_section(self.GREEN, NOW)
        github, action, _ = self.update(self.GREEN, issue(state="CLOSED", body=section))
        self.assertEqual(action, "keep")
        self.assertEqual([call for call in github.calls if call[0][0] != "issue"], [])

    def test_a_dry_run_changes_nothing(self):
        github, action, _ = self.update(self.FAILING, None, dry_run=True)
        self.assertEqual(action, "create")
        self.assertEqual(len(github.calls), 1)


class MainTest(unittest.TestCase):
    def test_runs_end_to_end_and_reports_the_counts(self):
        github = FakeGitHub(
            [workflow(1, "CI")], {1: [run(10, "success")]}, issues=[issue(body="x\n")])
        with contextlib.redirect_stdout(io.StringIO()) as output:
            status = main_health.main(["--repository", REPOSITORY], runner=github,
                                      clock=lambda: NOW)
        self.assertIn("1 passing", output.getvalue())
        self.assertEqual(status, 0)
        self.assertEqual(len(github.commands("issue", "close")), 1)

    def test_requires_a_repository(self):
        with mock.patch.dict(os.environ, clear=True), \
                contextlib.redirect_stderr(io.StringIO()), \
                self.assertRaises(SystemExit):
            main_health.main([], runner=FakeGitHub([], {}), clock=lambda: NOW)


class WorkflowTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        text = (WORKFLOWS / "main-health.yml").read_text()
        cls.text = text
        cls.workflow = yaml.load(text, Loader=yaml.BaseLoader)

    @staticmethod
    def triggers(path):
        document = yaml.load(path.read_text(), Loader=yaml.BaseLoader)
        return document["name"], document["on"]

    def test_names_every_workflow_that_runs_on_main_or_on_a_schedule(self):
        expected = set()
        for path in WORKFLOWS.glob("*.yml"):
            name, on = self.triggers(path)
            if path.name == "main-health.yml":
                continue
            pushes_to_main = "main" in (on.get("push") or {}).get("branches", [])
            if pushes_to_main or "schedule" in on:
                expected.add(name)
        patterns = self.workflow["on"]["workflow_run"]["workflows"]
        self.assertEqual({re.sub(r"\\(.)", r"\1", pattern) for pattern in patterns}, expected)

    def test_escapes_filter_pattern_characters_in_workflow_names(self):
        for pattern in self.workflow["on"]["workflow_run"]["workflows"]:
            with self.subTest(pattern=pattern):
                self.assertIsNone(re.search(r"(?<!\\)[*+?!\[\]]", pattern))

    def test_triggers_are_completed_main_runs_a_schedule_and_manual_dispatch(self):
        triggers = self.workflow["on"]
        self.assertEqual(triggers["workflow_run"]["types"], ["completed"])
        self.assertEqual(triggers["workflow_run"]["branches"], ["main"])
        self.assertEqual(len(triggers["schedule"]), 1)
        self.assertEqual(len(triggers["schedule"][0]["cron"].split()), 5)
        self.assertIn("workflow_dispatch", triggers)
        self.assertNotIn("pull_request", triggers)
        self.assertNotIn("pull_request_target", triggers)

    def test_permissions_are_read_only_except_for_issues(self):
        self.assertEqual(self.workflow["permissions"], {"contents": "read"})
        self.assertEqual(self.workflow["jobs"]["report"]["permissions"], {
            "actions": "read", "contents": "read", "issues": "write",
            "security-events": "read"})

    def test_debounces_bursts_with_one_cancelling_group(self):
        self.assertEqual(self.workflow["concurrency"],
                         {"group": "main-health", "cancel-in-progress": "true"})
        steps = self.workflow["jobs"]["report"]["steps"]
        wait = next(step for step in steps if step.get("run", "").startswith("sleep"))
        self.assertEqual(wait["if"], "github.event_name == 'workflow_run'")
        self.assertLess(steps.index(wait), len(steps) - 1)

    def test_checkout_is_pinned_sparse_and_keeps_no_credentials(self):
        step = self.workflow["jobs"]["report"]["steps"][0]
        self.assertRegex(step["uses"], r"\Aactions/checkout@[0-9a-f]{40}\Z")
        self.assertEqual(step["with"], {"sparse-checkout": "tools/ci/main_health.py",
                                        "persist-credentials": "false"})

    def test_the_script_runs_with_the_optional_token_and_no_other_secret(self):
        steps = self.workflow["jobs"]["report"]["steps"]
        update = steps[-1]
        self.assertIn("tools/ci/main_health.py", update["run"])
        self.assertEqual(update["env"],
                         {"GH_TOKEN": "${{ secrets.MAIN_HEALTH_TOKEN || github.token }}"})
        self.assertEqual(self.text.count("secrets."), 1)


if __name__ == "__main__":
    unittest.main()
