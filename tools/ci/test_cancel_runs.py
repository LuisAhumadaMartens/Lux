import contextlib
import io
import json
import subprocess
import unittest

import cancel_runs

REPOSITORY = "owner/lux"
SHA = "a" * 40
OTHER_SHA = "b" * 40


CLOSED_AT = "2026-01-02T10:00:00Z"


def run(identifier, sha=SHA, event="pull_request", created_at="2026-01-02T09:00:00Z"):
    return {"databaseId": identifier, "headSha": sha, "event": event, "workflowName": "CI",
            "createdAt": created_at}


class FakeGh:
    def __init__(self, listing):
        self.listing = listing
        self.calls = []

    def __call__(self, arguments, check=True):
        self.calls.append(arguments)
        if arguments[:2] == ["run", "list"]:
            status = arguments[arguments.index("--status") + 1]
            return subprocess.CompletedProcess(
                arguments, 0, stdout=json.dumps(self.listing.get(status, [])), stderr="")
        return subprocess.CompletedProcess(arguments, 0, stdout="", stderr="")

    def cancelled(self):
        return [int(call[-1]) for call in self.calls if call[:2] == ["run", "cancel"]]

    def listing_calls(self):
        return [call for call in self.calls if call[:2] == ["run", "list"]]


class PullRequestTest(unittest.TestCase):
    def test_cancels_queued_and_running_runs_of_the_head_commit(self):
        runner = FakeGh({"queued": [run(1), run(2)], "in_progress": [run(3)],
                         "waiting": [run(4)]})
        cancelled = cancel_runs.cancel_pull_request_runs(
            runner, REPOSITORY, "feature/x", SHA, 99)
        self.assertEqual(cancelled, [1, 2, 3, 4])
        self.assertEqual(runner.cancelled(), [1, 2, 3, 4])

    def test_keeps_runs_of_other_commits_and_the_calling_run(self):
        runner = FakeGh({"queued": [run(1, OTHER_SHA), run(2)], "in_progress": [run(99)]})
        cancelled = cancel_runs.cancel_pull_request_runs(
            runner, REPOSITORY, "feature/x", SHA, 99)
        self.assertEqual(cancelled, [2])
        self.assertEqual(runner.cancelled(), [2])

    def test_keeps_runs_created_after_the_pull_request_closed(self):
        runner = FakeGh({"queued": [run(1), run(2, created_at=CLOSED_AT),
                                    run(3, created_at="2026-01-02T10:00:01Z")]})
        cancelled = cancel_runs.cancel_pull_request_runs(
            runner, REPOSITORY, "feature/x", SHA, 99, CLOSED_AT)
        self.assertEqual(cancelled, [1, 2])
        self.assertEqual(runner.cancelled(), [1, 2])

    def test_lists_only_pull_request_runs_of_the_branch(self):
        runner = FakeGh({})
        cancel_runs.cancel_pull_request_runs(runner, REPOSITORY, "feature/x", SHA, 99)
        self.assertEqual(len(runner.listing_calls()), len(cancel_runs.ACTIVE_STATUSES))
        for call in runner.listing_calls():
            self.assertEqual(call[call.index("--branch") + 1], "feature/x")
            self.assertEqual(call[call.index("--event") + 1], "pull_request")
            self.assertEqual(call[call.index("--repo") + 1], REPOSITORY)

    def test_a_run_listed_under_two_statuses_is_cancelled_once(self):
        runner = FakeGh({"queued": [run(1)], "pending": [run(1)]})
        cancel_runs.cancel_pull_request_runs(runner, REPOSITORY, "feature/x", SHA, 99)
        self.assertEqual(runner.cancelled(), [1])

    def test_nothing_to_cancel(self):
        runner = FakeGh({})
        self.assertEqual(
            cancel_runs.cancel_pull_request_runs(runner, REPOSITORY, "feature/x", SHA, 99), [])
        self.assertEqual(runner.cancelled(), [])


class DuplicateScheduleTest(unittest.TestCase):
    REF = "owner/lux/.github/workflows/ci.yml@refs/heads/main"

    def test_workflow_file_comes_from_the_workflow_ref(self):
        self.assertEqual(cancel_runs.workflow_file(self.REF), "ci.yml")

    def test_cancels_itself_when_a_push_run_is_queued(self):
        runner = FakeGh({"queued": [run(5, event="push")]})
        duplicate = cancel_runs.skip_duplicate_schedule(runner, REPOSITORY, self.REF, SHA, 9)
        self.assertEqual(duplicate, 5)
        self.assertEqual(runner.cancelled(), [9])

    def test_cancels_itself_when_a_push_run_is_running(self):
        runner = FakeGh({"in_progress": [run(5, event="push")]})
        self.assertEqual(
            cancel_runs.skip_duplicate_schedule(runner, REPOSITORY, self.REF, SHA, 9), 5)
        self.assertEqual(runner.cancelled(), [9])

    def test_continues_when_no_push_run_covers_the_commit(self):
        runner = FakeGh({"queued": [run(5, OTHER_SHA, "push")]})
        self.assertIsNone(
            cancel_runs.skip_duplicate_schedule(runner, REPOSITORY, self.REF, SHA, 9))
        self.assertEqual(runner.cancelled(), [])

    def test_never_counts_itself_as_the_duplicate(self):
        runner = FakeGh({"in_progress": [run(9, event="push")]})
        self.assertIsNone(
            cancel_runs.skip_duplicate_schedule(runner, REPOSITORY, self.REF, SHA, 9))
        self.assertEqual(runner.cancelled(), [])

    def test_asks_only_for_push_runs_of_the_same_workflow_and_commit(self):
        runner = FakeGh({})
        cancel_runs.skip_duplicate_schedule(runner, REPOSITORY, self.REF, SHA, 9)
        for call in runner.listing_calls():
            self.assertEqual(call[call.index("--workflow") + 1], "ci.yml")
            self.assertEqual(call[call.index("--event") + 1], "push")
            self.assertEqual(call[call.index("--commit") + 1], SHA)


class MainTest(unittest.TestCase):
    def invoke(self, argv, environ, listing=None):
        runner = FakeGh(listing or {})
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            code = cancel_runs.main(argv, runner=runner, environ=environ)
        return code, runner, output.getvalue()

    def test_pull_request_command_reads_its_inputs_from_the_environment(self):
        environ = {"GITHUB_REPOSITORY": REPOSITORY, "GITHUB_RUN_ID": "99",
                   "HEAD_REF": "feature/x", "HEAD_SHA": SHA}
        code, runner, output = self.invoke(
            ["pull-request"], environ, {"queued": [run(1), run(99)]})
        self.assertEqual(code, 0)
        self.assertEqual(runner.cancelled(), [1])
        self.assertIn("cancelled 1 active runs", output)

    def test_pull_request_command_spares_runs_of_a_reopened_pull_request(self):
        environ = {"GITHUB_REPOSITORY": REPOSITORY, "GITHUB_RUN_ID": "99",
                   "HEAD_REF": "feature/x", "HEAD_SHA": SHA, "CLOSED_AT": CLOSED_AT}
        code, runner, _ = self.invoke(
            ["pull-request"], environ,
            {"queued": [run(1), run(2, created_at="2026-01-02T10:05:00Z")]})
        self.assertEqual(code, 0)
        self.assertEqual(runner.cancelled(), [1])

    def test_pull_request_command_requires_the_head(self):
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
            self.invoke(["pull-request"], {"GITHUB_REPOSITORY": REPOSITORY})

    def test_duplicate_schedule_command_cancels_the_scheduled_run(self):
        environ = {"GITHUB_REPOSITORY": REPOSITORY, "GITHUB_RUN_ID": "9", "GITHUB_SHA": SHA,
                   "GITHUB_WORKFLOW_REF": DuplicateScheduleTest.REF}
        code, runner, output = self.invoke(
            ["duplicate-schedule"], environ, {"queued": [run(5, event="push")]})
        self.assertEqual(code, 0)
        self.assertEqual(runner.cancelled(), [9])
        self.assertIn("push run 5", output)

    def test_duplicate_schedule_command_continues_without_a_duplicate(self):
        environ = {"GITHUB_REPOSITORY": REPOSITORY, "GITHUB_RUN_ID": "9", "GITHUB_SHA": SHA,
                   "GITHUB_WORKFLOW_REF": DuplicateScheduleTest.REF}
        code, runner, output = self.invoke(["duplicate-schedule"], environ)
        self.assertEqual(code, 0)
        self.assertEqual(runner.cancelled(), [])
        self.assertIn("continues", output)

    def test_a_missing_repository_is_an_error(self):
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
            self.invoke(["duplicate-schedule"], {})


if __name__ == "__main__":
    unittest.main()
