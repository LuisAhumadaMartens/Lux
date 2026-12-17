import datetime
import io
import json
import pathlib
import subprocess
import tempfile
import unittest
import urllib.error
import urllib.parse
from unittest import mock

import yaml

import daily_report

ROOT = pathlib.Path(__file__).resolve().parents[2]
REPOSITORY = "owner/lux"
UTC = datetime.timezone.utc
NOW = datetime.datetime(2026, 12, 17, 14, 17, tzinfo=UTC)
RECIPIENT = "maintainer@example.test"
API_KEY = "re_secret_key"


def completed(stdout="", returncode=0):
    return subprocess.CompletedProcess([], returncode, stdout=stdout, stderr="")


def hours_ago(hours):
    return (NOW - datetime.timedelta(hours=hours)).strftime("%Y-%m-%dT%H:%M:%SZ")


def milestone(title):
    return {"number": 1, "title": title, "description": "", "dueOn": None}


def pull_request(number, title, created, merged=None, closed=None, milestone_title=None,
                 draft=False):
    return {"number": number, "title": title, "url": f"https://example.test/pull/{number}",
            "isDraft": draft, "createdAt": hours_ago(created),
            "mergedAt": hours_ago(merged) if merged is not None else None,
            "closedAt": hours_ago(closed if closed is not None else merged)
            if (closed is not None or merged is not None) else None,
            "milestone": milestone(milestone_title) if milestone_title else None}


def issue(number, title, created, closed=None, labels=(), bot=False, milestone_title=None):
    return {"number": number, "title": title, "url": f"https://example.test/issues/{number}",
            "createdAt": hours_ago(created),
            "closedAt": hours_ago(closed) if closed is not None else None,
            "labels": [{"name": name} for name in labels],
            "author": {"login": "someone", "is_bot": bot},
            "milestone": milestone(milestone_title) if milestone_title else None}


def workflow(identifier, name):
    return {"id": identifier, "name": name, "state": "active",
            "path": f".github/workflows/{name.lower()}.yml"}


def run(identifier, conclusion):
    return {"id": identifier, "html_url": f"https://example.test/runs/{identifier}",
            "head_sha": "0123456789abcdef", "conclusion": conclusion}


def lines(items):
    return "\n".join(json.dumps(entry) for entry in items)


class FakeGitHub:
    def __init__(self, workflows=(), runs=None, jobs=None, pull_requests=(), open_pull_requests=(),
                 issues=(), milestones=(), alerts=None):
        self.workflows = list(workflows)
        self.runs = runs or {}
        self.jobs = jobs or {}
        self.pull_requests = list(pull_requests)
        self.open_pull_requests = list(open_pull_requests)
        self.issues = list(issues)
        self.milestones = list(milestones)
        self.alerts = {"code-scanning": [], "dependabot": [], "secret-scanning": []}
        self.alerts.update(alerts or {})
        self.calls = []

    def __call__(self, arguments, input_text=None, check=True):
        self.calls.append(arguments)
        if arguments[0] == "api":
            return self.api(arguments)
        noun, state = arguments[0], arguments[arguments.index("--state") + 1]
        if noun == "pr":
            return completed(json.dumps(
                self.open_pull_requests if state == "open" else self.pull_requests))
        assert noun == "issue" and state == "all"
        return completed(json.dumps(self.issues))

    def api(self, arguments):
        path = next(value for value in arguments[1:] if value.startswith("repos/"))
        route, _, query = path.partition("?")
        parameters = urllib.parse.parse_qs(query)
        parts = route.split("/")
        if route.endswith("/milestones"):
            return completed(lines(self.milestones))
        if route.endswith("/actions/workflows"):
            return completed(lines(self.workflows))
        if route.endswith("/runs") and "workflows" in parts:
            identifier = int(parts[parts.index("workflows") + 1])
            return completed(lines(self.runs.get(identifier, [])))
        if route.endswith("/jobs") and "runs" in parts:
            return completed(lines(self.jobs.get(int(parts[parts.index("runs") + 1]), [])))
        if route.endswith("/logs"):
            return completed("", 1)
        if route.endswith("/alerts"):
            dates = self.alerts[parts[-2]]
            if dates is None:
                return completed("", 1)
            if parts[-2] == "code-scanning":
                assert parameters["ref"] == ["refs/heads/main"]
            return completed("\n".join(dates))
        raise AssertionError(arguments)


def passing_main():
    return {"workflows": [workflow(1, "CI"), workflow(2, "Pages")],
            "runs": {1: [run(10, "success")], 2: [run(20, "success")]}}


def failing_main():
    return {"workflows": [workflow(1, "CI"), workflow(2, "Pages")],
            "runs": {1: [run(10, "failure")], 2: [run(20, "success")]},
            "jobs": {10: [{"id": 100, "name": "linux-gcc", "conclusion": "failure"}]}}


def build(**arguments):
    github = FakeGitHub(**arguments)
    return daily_report.build_report(daily_report.collect(github, REPOSITORY, NOW)), github


def titles(report):
    return [entry["heading"] for entry in report["sections"]]


def section_named(report, heading):
    return next(entry for entry in report["sections"] if entry["heading"] == heading)


def texts(entry):
    return [line["text"] for block in entry["groups"] for line in block["items"]]


class QuietDayTest(unittest.TestCase):
    def setUp(self):
        self.report, _ = build(**passing_main(), milestones=[
            {"title": "M1 · First Light", "open_issues": 3, "closed_issues": 7}])

    def test_has_no_attention_section_and_starts_with_the_totals(self):
        self.assertNotIn("Needs attention", titles(self.report))
        self.assertEqual(titles(self.report)[0], "Totals")

    def test_totals_state_every_count_as_zero(self):
        totals = texts(section_named(self.report, "Totals"))
        self.assertEqual(totals[0], "Main: passing, 2 workflows")
        self.assertEqual(totals[1], "Security: 0 open alerts, 0 new")
        self.assertIn("Pull requests: 0 opened, 0 merged, 0 closed unmerged; 0 open, "
                      "0 waiting more than 48 hours", totals)
        self.assertIn("Issues: 0 opened, 0 closed", totals)

    def test_says_when_nothing_happened(self):
        self.assertEqual(section_named(self.report, "Pull requests")["paragraphs"],
                         ["No pull request was opened, merged or closed."])
        self.assertEqual(section_named(self.report, "Issues")["paragraphs"],
                         ["No issue was opened or closed."])

    def test_milestones_show_progress_with_no_change(self):
        self.assertEqual(texts(section_named(self.report, "Milestone progress")), [
            "M1 · First Light: 7 of 10 closed (+0 closed, +0 opened in the last 24 hours)"])

    def test_subject_and_title_use_pacific_time(self):
        self.assertEqual(self.report["subject"],
                         "Lux daily report 2026-12-17: main passing, 0 pull requests merged")
        self.assertEqual(self.report["title"], "Lux daily report, Thursday 17 December 2026")
        self.assertEqual(self.report["stamp"],
                         "Previous 24 hours, Wed 06:17 to Thu 06:17 PST.")

    def test_summer_time_uses_daylight_saving(self):
        summer = datetime.datetime(2026, 7, 1, 14, 0, tzinfo=UTC)
        github = FakeGitHub(**passing_main())
        report = daily_report.build_report(daily_report.collect(github, REPOSITORY, summer))
        self.assertEqual(report["stamp"], "Previous 24 hours, Tue 07:00 to Wed 07:00 PDT.")


class BusyDayTest(unittest.TestCase):
    def setUp(self):
        self.report, self.github = build(
            **failing_main(),
            pull_requests=[
                pull_request(12, "Late fix", created=30, merged=2, milestone_title="M2 · Adaptive"),
                pull_request(3, "Early work", created=2, merged=1, milestone_title="M1 · First Light"),
                pull_request(5, "Stalled", created=2, milestone_title="M1 · First Light"),
                pull_request(8, "Abandoned", created=40, closed=3),
                pull_request(9, "Old and untouched", created=100),
                pull_request(11, "Quick", created=4, closed=3),
            ],
            open_pull_requests=[
                pull_request(5, "Stalled", created=2),
                pull_request(20, "Aged", created=72),
                pull_request(21, "Aged draft", created=90, draft=True),
                pull_request(22, "Oldest", created=200),
            ],
            issues=[
                issue(100, "Crash on seek", created=5, labels=["type:bug"]),
                issue(101, "Plain task", created=6, labels=["type:task"]),
                issue(102, "Follow-up for #12", created=7),
                issue(103, "Dependency bump", created=8, bot=True),
                issue(104, "Finished", created=70, closed=3, milestone_title="M1 · First Light"),
                issue(105, "Leak", created=9, labels=["area:security"]),
            ],
            milestones=[
                {"title": "M2 · Adaptive", "open_issues": 4, "closed_issues": 1},
                {"title": "M1 · First Light", "open_issues": 3, "closed_issues": 9},
            ],
            alerts={"code-scanning": [hours_ago(3), hours_ago(100)], "dependabot": None,
                    "secret-scanning": []})

    def test_attention_comes_first_and_lists_failures_alerts_and_agent_issues(self):
        self.assertEqual(titles(self.report)[:2], ["Needs attention", "Totals"])
        self.assertEqual(texts(section_named(self.report, "Needs attention")), [
            "Main is failing: CI",
            "1 new security alert in the last 24 hours",
            "#100 Crash on seek (opened)",
            "#102 Follow-up for #12 (opened)",
            "#103 Dependency bump (opened)",
            "#105 Leak (opened)",
        ])

    def test_totals_count_pull_requests_by_outcome(self):
        totals = texts(section_named(self.report, "Totals"))
        self.assertEqual(totals[0], "Main: failing, 1 of 2 workflows")
        self.assertEqual(totals[1], "Security: 2 open alerts, 1 new")
        self.assertIn("Pull requests: 3 opened, 2 merged, 2 closed unmerged; 4 open, "
                      "2 waiting more than 48 hours", totals)
        self.assertIn("Issues: 5 opened, 1 closed", totals)

    def test_pull_requests_are_grouped_by_milestone_in_order(self):
        entry = section_named(self.report, "Pull requests")
        self.assertEqual([block["title"] for block in entry["groups"]],
                         ["M1 · First Light", "M2 · Adaptive", "No milestone"])
        self.assertEqual(texts(entry), [
            "#3 Early work (opened and merged)", "#5 Stalled (opened)",
            "#12 Late fix (merged)",
            "#8 Abandoned (closed)", "#11 Quick (opened and closed)"])
        self.assertEqual(entry["groups"][0]["items"][0]["url"], "https://example.test/pull/3")

    def test_issues_separate_agent_findings_from_plain_openings(self):
        entry = section_named(self.report, "Issues")
        self.assertEqual([block["title"] for block in entry["groups"]], [
            "Opened by automation or agents, or needing a look", "Opened", "Closed"])
        self.assertEqual([[line["text"] for line in block["items"]] for block in entry["groups"]], [
            ["#100 Crash on seek", "#102 Follow-up for #12", "#103 Dependency bump", "#105 Leak"],
            ["#101 Plain task"], ["#104 Finished"]])

    def test_main_health_names_failing_jobs(self):
        entry = section_named(self.report, "Main health")
        self.assertEqual(texts(entry), ["CI failed on 0123456: linux-gcc"])
        self.assertEqual(entry["groups"][0]["items"][0]["url"], "https://example.test/runs/10")

    def test_security_reports_unreadable_alert_kinds(self):
        entry = section_named(self.report, "Security")
        self.assertEqual(entry["paragraphs"][0],
                         "2 open alerts: Code scanning 2, Dependabot not readable with this "
                         "token, Secret scanning 0.")

    def test_milestone_change_counts_opened_and_closed_items(self):
        progress = texts(section_named(self.report, "Milestone progress"))
        self.assertEqual(progress[0],
                         "M1 · First Light: 9 of 12 closed (+2 closed, +2 opened "
                         "in the last 24 hours)")
        self.assertEqual(progress[1],
                         "M2 · Adaptive: 1 of 5 closed (+1 closed, +0 opened "
                         "in the last 24 hours)")

    def test_queue_lists_aged_non_draft_pull_requests_oldest_first(self):
        entry = section_named(self.report, "Open pull request queue")
        self.assertEqual(entry["paragraphs"],
                         ["4 open pull requests, 1 draft, 2 waiting more than 48 hours."])
        self.assertEqual(texts(entry), ["#22 Oldest (open 8 days)", "#20 Aged (open 3 days)"])

    def test_subject_flags_failing_main_and_new_alerts(self):
        self.assertEqual(self.report["subject"],
                         "Lux daily report 2026-12-17: main failing, 2 pull requests merged, "
                         "1 new security alert")

    def test_every_listing_asks_github_only_for_the_window(self):
        searches = [call[call.index("--search") + 1] for call in self.github.calls
                    if "--search" in call]
        self.assertEqual(searches, ["updated:>=2026-12-16T14:17:00Z"] * 2)


class ManyFailuresTest(unittest.TestCase):
    def test_lists_a_few_failing_tests_and_counts_the_rest(self):
        github = FakeGitHub(**failing_main())
        log = "The following tests FAILED:\n" + "\n".join(
            f"\t{index} - suite.Case{index} (Failed)" for index in range(8))
        original = github.api

        def api(arguments):
            if arguments[-1].endswith("/logs"):
                return completed(log)
            return original(arguments)

        github.api = api
        report = daily_report.build_report(daily_report.collect(github, REPOSITORY, NOW))
        self.assertEqual(texts(section_named(report, "Main health")), [
            "CI failed on 0123456: linux-gcc",
            "test: suite.Case0 (Failed)", "test: suite.Case1 (Failed)",
            "test: suite.Case2 (Failed)", "test: suite.Case3 (Failed)",
            "test: suite.Case4 (Failed)", "and 3 more failing tests"])


class RenderingTest(unittest.TestCase):
    def setUp(self):
        self.report, _ = build(
            **failing_main(),
            pull_requests=[pull_request(7, "Fix <b>markup</b> & more", created=2, merged=1,
                                        milestone_title="M1 · First Light")])

    def test_text_lists_links_after_titles(self):
        text = daily_report.render_text(self.report)
        self.assertIn("NEEDS ATTENTION\n- Main is failing: CI\n", text)
        self.assertIn("M1 · First Light:\n- #7 Fix <b>markup</b> & more (opened and merged) "
                      "(https://example.test/pull/7)\n", text)
        self.assertTrue(text.endswith("\n"))
        self.assertFalse(text.endswith("\n\n"))

    def test_html_escapes_titles_and_links_items(self):
        page = daily_report.render_html(self.report)
        self.assertIn('<li><a href="https://example.test/pull/7">#7 Fix &lt;b&gt;markup'
                      "&lt;/b&gt; &amp; more (opened and merged)</a></li>", page)
        self.assertNotIn("<b>markup", page)
        self.assertIn("<h2>Totals</h2>", page)

    def test_markdown_uses_headings_and_links(self):
        text = daily_report.render_markdown(self.report)
        self.assertIn("## Pull requests", text)
        self.assertIn("### M1 · First Light", text)
        self.assertIn("- [#7 Fix <b>markup</b> & more (opened and merged)]"
                      "(https://example.test/pull/7)", text)


class RecordedOpener:
    def __init__(self, status=200, error=None):
        self.status = status
        self.error = error
        self.requests = []

    def __call__(self, request, timeout):
        self.requests.append((request, timeout))
        if self.error:
            raise self.error
        response = mock.MagicMock()
        response.status = self.status
        response.__enter__.return_value = response
        return response


class SendTest(unittest.TestCase):
    def setUp(self):
        self.report, _ = build(**passing_main())

    def test_posts_both_bodies_to_the_resend_api(self):
        opener = RecordedOpener()
        status = daily_report.send(self.report, API_KEY, [RECIPIENT, "second@example.test"], opener)
        self.assertEqual(status, 200)
        request, timeout = opener.requests[0]
        self.assertEqual(request.full_url, "https://api.resend.com/emails")
        self.assertEqual(request.get_method(), "POST")
        self.assertEqual(request.get_header("Authorization"), f"Bearer {API_KEY}")
        self.assertEqual(request.get_header("Content-type"), "application/json")
        self.assertEqual(request.get_header("User-agent"), "lux-daily-report")
        self.assertEqual(timeout, daily_report.TIMEOUT_SECONDS)
        payload = json.loads(request.data)
        self.assertEqual(payload["from"], "Lux Dev <dev@mail.lux.cat>")
        self.assertEqual(payload["to"], [RECIPIENT, "second@example.test"])
        self.assertEqual(payload["reply_to"], payload["to"])
        self.assertEqual(payload["subject"], self.report["subject"])
        self.assertEqual(payload["text"], daily_report.render_text(self.report))
        self.assertEqual(payload["html"], daily_report.render_html(self.report))

    def test_http_errors_become_send_errors_without_the_response_body(self):
        error = urllib.error.HTTPError("https://api.resend.com/emails", 422, "bad", {},
                                       io.BytesIO(RECIPIENT.encode()))
        self.addCleanup(error.close)
        with self.assertRaises(daily_report.SendError) as caught:
            daily_report.send(self.report, API_KEY, [RECIPIENT], RecordedOpener(error=error))
        self.assertEqual(str(caught.exception), "the mail service answered HTTP 422")

    def test_network_errors_become_send_errors(self):
        for error in (urllib.error.URLError("down"), TimeoutError()):
            with self.subTest(error=type(error).__name__):
                with self.assertRaises(daily_report.SendError):
                    daily_report.send(self.report, API_KEY, [RECIPIENT],
                                      RecordedOpener(error=error))

    def test_recipients_split_on_commas_and_whitespace(self):
        self.assertEqual(daily_report.split_recipients(" a@x.test, b@x.test\nc@x.test ,"),
                         ["a@x.test", "b@x.test", "c@x.test"])
        self.assertEqual(daily_report.split_recipients(None), [])
        self.assertEqual(daily_report.split_recipients(""), [])


class MainTest(unittest.TestCase):
    def run_main(self, environment, arguments=(), opener=None):
        output = io.StringIO()
        errors = io.StringIO()
        with mock.patch("sys.stdout", output), mock.patch("sys.stderr", errors):
            code = daily_report.main(
                ["--repository", REPOSITORY, *arguments], runner=FakeGitHub(**passing_main()),
                clock=lambda: NOW, opener=opener or RecordedOpener(), environment=environment)
        return code, output.getvalue(), errors.getvalue()

    def test_dry_run_prints_the_report_and_sends_nothing(self):
        opener = RecordedOpener()
        code, output, _ = self.run_main(
            {"REPORT_API_KEY": API_KEY, "REPORT_TO": RECIPIENT}, ["--dry-run"], opener)
        self.assertEqual(code, 0)
        self.assertTrue(output.startswith("Lux daily report, Thursday 17 December 2026\n"))
        self.assertIn("TOTALS", output)
        self.assertEqual(opener.requests, [])

    def test_sends_when_both_secrets_are_set_and_never_prints_them(self):
        opener = RecordedOpener()
        code, output, errors = self.run_main(
            {"REPORT_API_KEY": API_KEY, "REPORT_TO": RECIPIENT}, opener=opener)
        self.assertEqual(code, 0)
        self.assertEqual(len(opener.requests), 1)
        self.assertEqual(output, "The report was sent (HTTP 200).\n")
        for text in (output, errors):
            self.assertNotIn(RECIPIENT, text)
            self.assertNotIn(API_KEY, text)

    def test_missing_secrets_write_the_job_summary_and_succeed(self):
        with tempfile.TemporaryDirectory() as directory:
            summary = pathlib.Path(directory) / "summary.md"
            for environment in ({}, {"REPORT_API_KEY": API_KEY}, {"REPORT_TO": RECIPIENT}):
                with self.subTest(environment=sorted(environment)):
                    opener = RecordedOpener()
                    code, output, _ = self.run_main(
                        {**environment, "GITHUB_STEP_SUMMARY": str(summary)}, opener=opener)
                    self.assertEqual(code, 0)
                    self.assertEqual(opener.requests, [])
                    self.assertIn("written to the job summary", output)
            text = summary.read_text()
            self.assertEqual(text.count("# Lux daily report, Thursday 17 December 2026"), 3)
            self.assertNotIn(RECIPIENT, text)
            self.assertNotIn(API_KEY, text)

    def test_missing_secrets_without_a_summary_file_still_succeed(self):
        code, output, _ = self.run_main({})
        self.assertEqual(code, 0)
        self.assertEqual(output, "REPORT_API_KEY or REPORT_TO is not set, so the report was "
                                 "not sent.\n")

    def test_a_failed_send_fails_the_run_without_leaking_secrets(self):
        error = urllib.error.HTTPError("https://api.resend.com/emails", 403, "no", {}, None)
        code, output, errors = self.run_main(
            {"REPORT_API_KEY": API_KEY, "REPORT_TO": RECIPIENT},
            opener=RecordedOpener(error=error))
        self.assertEqual(code, 1)
        self.assertEqual(errors, "The report was not sent: the mail service answered HTTP 403.\n")
        self.assertNotIn(RECIPIENT, output + errors)

    def test_repository_is_required(self):
        with mock.patch("sys.stderr", io.StringIO()), self.assertRaises(SystemExit):
            daily_report.main([], runner=FakeGitHub(), clock=lambda: NOW, environment={})

    def test_repository_comes_from_the_environment(self):
        output = io.StringIO()
        with mock.patch("sys.stdout", output):
            code = daily_report.main(
                ["--dry-run"], runner=FakeGitHub(**passing_main()), clock=lambda: NOW,
                environment={"GITHUB_REPOSITORY": REPOSITORY})
        self.assertEqual(code, 0)


class WorkflowTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        text = (ROOT / ".github/workflows/daily-report.yml").read_text()
        cls.text = text
        cls.workflow = yaml.load(text, Loader=yaml.BaseLoader)
        cls.job = cls.workflow["jobs"]["report"]

    def test_runs_once_a_day_early_in_the_morning_pacific_and_on_dispatch(self):
        triggers = self.workflow["on"]
        self.assertEqual(set(triggers), {"schedule", "workflow_dispatch"})
        self.assertEqual(len(triggers["schedule"]), 1)
        minute, hour, *rest = triggers["schedule"][0]["cron"].split()
        self.assertEqual(rest, ["*", "*", "*"])
        self.assertIn(int(hour), (13, 14, 15))
        self.assertTrue(0 <= int(minute) < 60)

    def test_permissions_are_read_only(self):
        self.assertEqual(self.workflow["permissions"], {"contents": "read"})
        self.assertEqual(self.job["permissions"], {
            "actions": "read", "contents": "read", "issues": "read", "pull-requests": "read",
            "security-events": "read"})

    def test_runs_only_on_main(self):
        self.assertEqual(self.job["if"], "github.ref == 'refs/heads/main'")

    def test_secrets_come_from_the_report_environment(self):
        self.assertEqual(self.job["environment"], "report")

    def test_checks_out_only_the_scripts_without_credentials(self):
        (checkout,) = [step for step in self.job["steps"]
                       if step.get("uses", "").startswith("actions/checkout@")]
        self.assertEqual(checkout["with"]["persist-credentials"], "false")
        self.assertEqual(set(checkout["with"]["sparse-checkout"].split()),
                         {"tools/ci/daily_report.py", "tools/ci/main_health.py"})

    def test_secrets_reach_only_the_step_that_runs_the_script(self):
        holders = [step for step in self.job["steps"] if "secrets." in str(step)]
        self.assertEqual(len(holders), 1)
        step = holders[0]
        self.assertEqual(step["run"], "python3 tools/ci/daily_report.py "
                                      "--repository \"$GITHUB_REPOSITORY\"")
        self.assertEqual(step["env"]["REPORT_API_KEY"], "${{ secrets.REPORT_API_KEY }}")
        self.assertEqual(step["env"]["REPORT_TO"], "${{ secrets.REPORT_TO }}")
        self.assertEqual(step["env"]["GH_TOKEN"], "${{ secrets.MAIN_HEALTH_TOKEN || github.token }}")

    def test_no_smtp_secrets_remain(self):
        self.assertNotIn("SMTP", self.text)

    def test_main_health_tracks_the_workflow(self):
        health = yaml.load((ROOT / ".github/workflows/main-health.yml").read_text(),
                           Loader=yaml.BaseLoader)
        self.assertIn(self.workflow["name"], health["on"]["workflow_run"]["workflows"])


if __name__ == "__main__":
    unittest.main()
