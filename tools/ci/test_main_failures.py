import contextlib
import http.client
import io
import json
import os
import re
import tempfile
import unittest
import urllib.error
import urllib.parse
from unittest import mock

import main_failures
from main_failures import EvidenceError, attempt_jobs, baseline_attempt, report, shared_failures
from require_ci_jobs import validation_error

BASE = "https://api.github.com/repos/lux/lux/actions"
ENVIRON = {"GITHUB_REPOSITORY": "lux/lux", "GITHUB_TOKEN": "token",
           "GITHUB_RUN_ID": "9", "GITHUB_RUN_ATTEMPT": "3"}

WORKFLOW = """on: push
jobs:
  wasm:
    name: WebAssembly builds and loader smoke
  tidy:
    name: Check C++ lint and feature policy (${{ matrix.shard }})
  site:
    name: Documentation site
    uses: ./.github/workflows/site.yml
  gcc-pull-request:
    name: Linux x64 GCC 15 (pull request)
  format:
    runs-on: ubuntu-26.04
  build:
    name: ${{ matrix.name }}
    strategy:
      matrix:
        include:
          - name: Linux x64 GCC 15
          - name: Linux x64 Clang ${{ needs.changes.outputs.llvm_major }}
  fuzz:
    name: Linux x64 Clang ${{ needs.changes.outputs.llvm_major }} libFuzzer smoke
  ci-ok:
    name: ci-ok
"""


class MainFailuresTest(unittest.TestCase):
    def job(self, name, conclusion="failure", failed_step="Run tests"):
        steps = [{"name": failed_step, "conclusion": "failure"}] if failed_step else []
        return {"name": name, "conclusion": conclusion, "steps": steps}

    def test_an_instance_no_job_accounts_for_keeps_every_failure_blocking(self):
        shared = [self.job("WebAssembly builds and loader smoke")]
        for conclusion in ("failure", "success", "skipped", None):
            pr = shared + [self.job("Linux arm64 GCC 15", conclusion)]
            with self.assertRaisesRegex(EvidenceError, "Linux arm64 GCC 15"):
                shared_failures(WORKFLOW, shared, pr)

    def test_an_instance_two_jobs_could_own_keeps_every_failure_blocking(self):
        workflow = WORKFLOW + "  smoke:\n    name: WebAssembly builds and loader smoke\n"
        jobs = [self.job("WebAssembly builds and loader smoke")]
        with self.assertRaises(EvidenceError):
            shared_failures(workflow, jobs, jobs)

    def test_a_non_reusable_job_cannot_own_a_nested_job(self):
        shared = [self.job("WebAssembly builds and loader smoke")]
        pr = shared + [self.job("WebAssembly builds and loader smoke / Other")]
        with self.assertRaisesRegex(EvidenceError, "Other"):
            shared_failures(WORKFLOW, shared, pr)

    def test_ignored_label_name_prefix_preserves_shared_failure_matching(self):
        prefix = main_failures.IGNORED_LABEL_NAME_PREFIX
        workflow = re.sub(r"(?m)^    name: ", "    name: " + prefix, WORKFLOW)
        shared = [self.job("WebAssembly builds and loader smoke"),
                  self.job("Linux x64 GCC 15"),
                  self.job("Documentation site / Test site")]
        skipped = ("${{ (((github.event.action == 'labeled') && (github.event.label.name != 'full-ci') "
                   "&& 'Ignored label / ') || '') }}")
        pr = shared + [self.job(skipped + "Check C++ lint and feature policy (${{ matrix.shard }})",
                                "skipped"), self.job(skipped + "${{ matrix.name }}", "skipped")]
        self.assertEqual(shared_failures(workflow, shared, pr), ["build", "site", "wasm"])

    def test_skipped_matrices_can_share_an_unexpanded_name(self):
        workflow = WORKFLOW.replace("  ci-ok:",
                                    "  other:\n    name: ${{ matrix.name }}\n  ci-ok:")
        shared = [self.job("WebAssembly builds and loader smoke")]
        skipped = [self.job("matrix.name", "skipped", None)] * 2
        self.assertEqual(shared_failures(workflow, shared, shared + skipped), ["wasm"])

    def test_skipped_jobs_keep_their_unexpanded_names(self):
        shared = [self.job("WebAssembly builds and loader smoke")]
        skipped = [self.job(name, "skipped", None) for name in (
            "matrix.name", "Check C++ lint and feature policy (${{ matrix.shard }})",
            "Linux x64 Clang ${{ needs.changes.outputs.llvm_major }} libFuzzer smoke")]
        self.assertEqual(shared_failures(WORKFLOW, shared, shared + skipped), ["wasm"])

    def test_an_unexpanded_name_that_ran_keeps_every_failure_blocking(self):
        shared = [self.job("WebAssembly builds and loader smoke")]
        for conclusion in ("failure", "success", "cancelled", None):
            with self.assertRaisesRegex(EvidenceError, "matrix.name"):
                shared_failures(WORKFLOW, shared, shared + [self.job("matrix.name", conclusion)])

    def test_the_aggregate_job_is_never_waived(self):
        jobs = [self.job("ci-ok"), self.job("WebAssembly builds and loader smoke")]
        self.assertEqual(shared_failures(WORKFLOW, jobs, jobs), ["wasm"])

    def test_maps_shared_failures_to_job_ids(self):
        shared = [self.job("WebAssembly builds and loader smoke"),
                  self.job("Check C++ lint and feature policy (2)"),
                  self.job("Documentation site / Build and check the site"),
                  self.job("format"),
                  self.job("Linux x64 Clang 21")]
        self.assertEqual(shared_failures(WORKFLOW, shared, shared),
                         ["build", "format", "site", "tidy", "wasm"])

    def test_full_gcc_job_does_not_waive_reduced_gcc_failure(self):
        main = [self.job("Linux x64 GCC 15")]
        pr = [self.job("Linux x64 GCC 15 (pull request)")]
        self.assertEqual(shared_failures(WORKFLOW, main, pr), [])

    def test_new_matrix_and_reusable_jobs_remain_blocking(self):
        known = [self.job("Check C++ lint and feature policy (2)"),
                 self.job("Documentation site / Build and check the site")]
        pr = known + [self.job("Check C++ lint and feature policy (1)"),
                      self.job("Documentation site / Build the playback engine")]
        self.assertEqual(shared_failures(WORKFLOW, known, pr), [])

    def test_cancelled_reusable_jobs_remain_blocking(self):
        known = [self.job("Documentation site / Build and check the site")]
        pr = known + [self.job("Documentation site / Build the playback engine", "cancelled")]
        self.assertEqual(shared_failures(WORKFLOW, known, pr), [])

    def test_new_step_failure_in_the_same_job_remains_blocking(self):
        main = [self.job("WebAssembly builds and loader smoke")]
        pr = [self.job("WebAssembly builds and loader smoke", failed_step="Build")]
        self.assertEqual(shared_failures(WORKFLOW, main, pr), [])

    def test_failure_without_a_failed_step_remains_blocking(self):
        jobs = [self.job("WebAssembly builds and loader smoke", failed_step=None)]
        self.assertEqual(shared_failures(WORKFLOW, jobs, jobs), [])

    def test_build_and_fuzz_jobs_do_not_overlap(self):
        jobs = [self.job("Linux x64 Clang 21 libFuzzer smoke")]
        self.assertEqual(shared_failures(WORKFLOW, jobs, jobs), ["fuzz"])


def listed_run(run_id=7, attempt=2, conclusion="failure", event="push", branch="main"):
    return {"id": run_id, "run_attempt": attempt, "status": "completed",
            "conclusion": conclusion, "event": event, "head_branch": branch}


def listed_job(job_id, name, run_id, attempt, conclusion="failure", status="completed"):
    steps = [{"name": "Run tests", "conclusion": "failure"}] if conclusion == "failure" else []
    return {"id": job_id, "run_id": run_id, "run_attempt": attempt, "name": name,
            "status": status, "conclusion": conclusion, "steps": steps}


class FakeGitHub:
    def __init__(self, runs, jobs):
        self.runs = runs
        self.jobs = jobs
        self.urls = []

    def __call__(self, url, token):
        self.urls.append(url)
        path, _, query = url.removeprefix(BASE).partition("?")
        if path == "/workflows/ci.yml/runs":
            return {"workflow_runs": self.runs}
        match = re.fullmatch(r"/runs/(\d+)/attempts/(\d+)/jobs", path)
        jobs = self.jobs[int(match[1]), int(match[2])]
        page = int(dict(urllib.parse.parse_qsl(query))["page"])
        return {"total_count": len(jobs), "jobs": jobs[(page - 1) * 100:page * 100]}


class EvidenceTest(unittest.TestCase):
    NOTHING = {"run": None, "attempt": None, "jobs": []}

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.workflow = os.path.join(directory.name, "ci.yml")
        with open(self.workflow, "w", encoding="utf-8") as handle:
            handle.write(WORKFLOW)

    def github(self, main_jobs=None, pr_jobs=None, runs=None, first_jobs=None):
        wasm = "WebAssembly builds and loader smoke"
        return FakeGitHub([listed_run()] if runs is None else runs, {
            (7, 2): [listed_job(1, wasm, 7, 2)] if main_jobs is None else main_jobs,
            (9, 1): [listed_job(4, wasm, 9, 1),
                     listed_job(5, "ci-ok", 9, 1, "success")]
            if first_jobs is None else first_jobs,
            (9, 3): [listed_job(2, wasm, 9, 3),
                     listed_job(3, "ci-ok", 9, 3, None, "in_progress")]
            if pr_jobs is None else pr_jobs})

    def report(self, fetch, environ=ENVIRON):
        return report(environ, fetch, self.workflow)

    def assert_nothing_waived(self, fetch, diagnostic, environ=ENVIRON):
        result, message = self.report(fetch, environ)
        self.assertEqual(result, self.NOTHING)
        self.assertRegex(message, diagnostic)

    def test_reads_both_sides_from_their_own_attempts(self):
        github = self.github()
        self.assertEqual(self.report(github), ({"run": 7, "attempt": 2, "jobs": ["wasm"]}, ""))
        self.assertEqual(github.urls, [
            BASE + "/workflows/ci.yml/runs?branch=main&event=push&status=completed&per_page=20",
            BASE + "/runs/7/attempts/2/jobs?per_page=100&page=1",
            BASE + "/runs/9/attempts/3/jobs?per_page=100&page=1",
            BASE + "/runs/9/attempts/1/jobs?per_page=100&page=1"])

    def test_a_partial_rerun_cannot_waive_an_unobserved_matrix_failure(self):
        shared_name = "Check C++ lint and feature policy (1)"
        first_jobs = [listed_job(6, shared_name, 9, 1),
                      listed_job(7, "Check C++ lint and feature policy (2)", 9, 1),
                      listed_job(8, "ci-ok", 9, 1)]
        main_jobs = [listed_job(1, shared_name, 7, 2)]
        pr_jobs = [listed_job(2, shared_name, 9, 3),
                   listed_job(3, "ci-ok", 9, 3, None, "in_progress")]
        self.assert_nothing_waived(self.github(main_jobs, pr_jobs, first_jobs=first_jobs),
                                  "did not list the original set of jobs")

    def test_a_missing_step_conclusion_cannot_hide_a_failure(self):
        job = listed_job(2, "WebAssembly builds and loader smoke", 9, 3)
        job["steps"].append({"name": "Run extra tests"})
        self.assert_nothing_waived(self.github(pr_jobs=[job]), "no usable conclusion")

    def test_a_job_of_a_newer_main_attempt_waives_nothing(self):
        jobs = [listed_job(1, "WebAssembly builds and loader smoke", 7, 3)]
        self.assert_nothing_waived(self.github(main_jobs=jobs), "attempt 2 of run 7")

    def test_a_job_of_another_pull_request_attempt_or_run_waives_nothing(self):
        for run_id, attempt in ((9, 2), (8, 3)):
            jobs = [listed_job(2, "WebAssembly builds and loader smoke", run_id, attempt)]
            self.assert_nothing_waived(self.github(pr_jobs=jobs), "attempt 3 of run 9")

    def test_an_unfinished_job_in_the_main_attempt_waives_nothing(self):
        jobs = [listed_job(1, "WebAssembly builds and loader smoke", 7, 2),
                listed_job(4, "Documentation site", 7, 2, None, "in_progress")]
        self.assert_nothing_waived(self.github(main_jobs=jobs), "unfinished")

    def test_an_unplaced_pull_request_job_waives_nothing(self):
        jobs = [listed_job(2, "WebAssembly builds and loader smoke", 9, 3),
                listed_job(5, "Linux arm64 GCC 15", 9, 3)]
        self.assert_nothing_waived(self.github(pr_jobs=jobs), "Linux arm64 GCC 15")

    def test_takes_the_newest_run_that_concluded(self):
        runs = [listed_run(8, 1, "cancelled"), listed_run(), listed_run(6, 1, "success")]
        self.assertEqual(self.report(self.github(runs=runs))[0]["run"], 7)

    def test_without_a_concluded_run_nothing_is_compared(self):
        github = self.github(runs=[listed_run(8, 1, "cancelled")])
        self.assertEqual(self.report(github), (self.NOTHING, ""))
        self.assertEqual(len(github.urls), 1)

    def test_a_green_main_attempt_waives_nothing(self):
        jobs = [listed_job(1, "WebAssembly builds and loader smoke", 7, 2, "success")]
        github = self.github(main_jobs=jobs, runs=[listed_run(conclusion="success")])
        self.assertEqual(self.report(github), ({"run": 7, "attempt": 2, "jobs": []}, ""))

    def test_a_listed_run_that_is_not_a_push_to_main_waives_nothing(self):
        for run in (listed_run(event="schedule"), listed_run(event="workflow_dispatch"),
                    listed_run(branch="staging")):
            self.assert_nothing_waived(self.github(runs=[run]), "not a push to main")

    def test_reads_every_page_of_an_attempt(self):
        jobs = [listed_job(100 + index, f"Job {index}", 7, 2, "success") for index in range(150)]
        jobs[120] = listed_job(1, "WebAssembly builds and loader smoke", 7, 2)
        github = self.github(main_jobs=jobs)
        self.assertEqual(self.report(github)[0]["jobs"], ["wasm"])
        self.assertIn(BASE + "/runs/7/attempts/2/jobs?per_page=100&page=2", github.urls)

    def test_an_incomplete_job_list_waives_nothing(self):
        jobs = [listed_job(index, f"Job {index}", 7, 2, "success") for index in range(100)]
        for message, responses in (
                ("incomplete", [{"total_count": 2, "jobs": jobs[:1]}]),
                ("incomplete", [{"total_count": 101, "jobs": jobs},
                                {"total_count": 101, "jobs": []}]),
                ("repeats job", [{"total_count": 101, "jobs": jobs},
                                 {"total_count": 101, "jobs": jobs[:1]}]),
                ("changed", [{"total_count": 101, "jobs": jobs},
                             {"total_count": 100, "jobs": []}])):
            with self.subTest(responses[-1]["total_count"], jobs=len(responses[-1]["jobs"])):
                replies = iter(responses)
                with self.assertRaisesRegex(EvidenceError, message):
                    attempt_jobs(lambda url: next(replies), BASE, 7, 2)

    def test_a_malformed_response_waives_nothing(self):
        job = listed_job(1, "WebAssembly builds and loader smoke", 7, 2)
        for name, response in {
                "list": [job],
                "no count": {"jobs": [job]},
                "no jobs": {"total_count": 1},
                "text count": {"total_count": "1", "jobs": [job]},
                "no name": {"total_count": 1, "jobs": [{**job, "name": None}]},
                "boolean id": {"total_count": 1, "jobs": [{**job, "id": True}]},
                "steps": {"total_count": 1, "jobs": [{**job, "steps": "Run tests"}]},
                "null steps": {"total_count": 1, "jobs": [{**job, "steps": None}]},
                "null completed conclusion": {
                    "total_count": 1, "jobs": [{**job, "conclusion": None}]},
                "unknown conclusion": {
                    "total_count": 1, "jobs": [{**job, "conclusion": "unknown"}]},
                "unfinished failure": {
                    "total_count": 1, "jobs": [{**job, "status": "in_progress"}]},
                "step": {"total_count": 1, "jobs": [{**job, "steps": ["Run tests"]}]},
                "job": {"total_count": 1, "jobs": ["wasm"]}}.items():
            with self.subTest(name), self.assertRaises(EvidenceError):
                attempt_jobs(lambda url: response, BASE, 7, 2)
        for response in ([], {}, {"workflow_runs": [{"id": 7}]}, {"workflow_runs": ["7"]}):
            with self.subTest(response), self.assertRaises(EvidenceError):
                baseline_attempt(lambda url: response, BASE)
        self.assert_nothing_waived(lambda url, token: [], "workflow_runs")

    def test_transport_and_protocol_errors_waive_nothing(self):
        rejected = urllib.error.HTTPError(BASE, 502, "Bad Gateway", {}, io.BytesIO())
        self.addCleanup(rejected.close)
        for error in (urllib.error.URLError("unreachable"),
                      rejected,
                      TimeoutError("timed out"),
                      http.client.RemoteDisconnected("closed"),
                      http.client.BadStatusLine("HTP/1.1"),
                      http.client.IncompleteRead(b'{"workflow_runs"', 40)):
            with self.subTest(error), mock.patch.object(
                    main_failures.urllib.request, "urlopen", side_effect=error):
                self.assert_nothing_waived(main_failures.api, "no failure is waived")

    def test_a_truncated_response_waives_nothing(self):
        for read in ({"return_value": b'{"workflow_runs": [{"id": 7, "run_att'},
                     {"side_effect": http.client.IncompleteRead(b'{"workflow_runs"', 40)}):
            response = mock.MagicMock()
            response.__enter__.return_value.read.configure_mock(**read)
            with self.subTest(read), mock.patch.object(
                    main_failures.urllib.request, "urlopen", return_value=response):
                self.assert_nothing_waived(main_failures.api, "no failure is waived")

    def test_a_missing_input_waives_nothing(self):
        for name in ENVIRON:
            environ = {key: value for key, value in ENVIRON.items() if key != name}
            self.assert_nothing_waived(self.github(), name, environ)
        self.assert_nothing_waived(self.github(), "invalid literal",
                                   {**ENVIRON, "GITHUB_RUN_ATTEMPT": "latest"})
        result, message = report(ENVIRON, self.github(), self.workflow + ".missing")
        self.assertEqual(result, self.NOTHING)
        self.assertIn("no failure is waived", message)

    def test_main_prints_an_empty_waiver_and_a_diagnostic_when_the_api_fails(self):
        output = io.StringIO()
        errors = io.StringIO()
        with mock.patch.dict(os.environ, ENVIRON), mock.patch.object(
                main_failures.urllib.request, "urlopen",
                side_effect=urllib.error.URLError("unreachable")), \
                contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
            self.assertEqual(main_failures.main(), 0)
        self.assertEqual(json.loads(output.getvalue()), self.NOTHING)
        self.assertEqual(output.getvalue().count("\n"), 1)
        self.assertIn("no failure is waived", errors.getvalue())


class KnownMainFailureTest(unittest.TestCase):
    def needs(self, wasm):
        flags = {"full_ci": "false", "desktop_pressure": "false",
                 "windows_freetype": "false", "cxx": "false",
                 "tokens": "false", "site": "false", "shaders": "false",
                 "parser_perf": "false", "av_sync": "false", "wasm": "true",
                 "cpp_reference": "false", "gcc": "false"}
        names = ("changes", "actionlint", "attribution", "settings", "conformance",
                 "compatibility")
        needs = {name: {"result": "success"} for name in names}
        needs["changes"]["outputs"] = flags
        for name in ("licence", "conformance-remote", "format", "tokens",
                     "tokens_swift", "tokens_validate", "themes_official", "prose",
                     "site", "shaders", "parser-instructions", "tidy", "build",
                     "sanitizers", "scheduled-playback", "fuzz", "windows", "av_sync", "cpp-reference",
                     "gcc-pull-request", "macos-pull-request"):
            needs[name] = {"result": "skipped"}
        needs["wasm"] = {"result": wasm}
        return needs

    def test_pull_request_tolerates_a_failure_that_main_shares(self):
        self.assertEqual(validation_error(self.needs("failure"), "pull_request",
                                          frozenset({"wasm"})), "")

    def test_new_failures_and_pushes_still_fail(self):
        self.assertIn("wasm", validation_error(self.needs("failure"), "pull_request"))
        self.assertIn("wasm", validation_error(self.needs("failure"), "push",
                                               frozenset({"wasm"})))
        self.assertIn("wasm", validation_error(self.needs("cancelled"), "pull_request",
                                               frozenset({"wasm"})))


if __name__ == "__main__":
    unittest.main()
