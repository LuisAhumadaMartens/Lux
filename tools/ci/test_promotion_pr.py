import subprocess
import unittest
from unittest import mock

import promotion_pr
from promotion_pr import closed_issues, promoted_pulls, promotion_body

REPO = "Owner/Lux"


class ClosedIssuesTest(unittest.TestCase):
    def test_every_closing_keyword_closes(self):
        for keyword in ("close", "closes", "closed", "fix", "fixes", "fixed",
                        "resolve", "resolves", "resolved", "Closes", "FIXES"):
            with self.subTest(keyword=keyword):
                self.assertEqual(closed_issues(f"{keyword} #12", REPO), [12])

    def test_colon_and_full_references_close(self):
        body = ("Closes: #1\nFixes Owner/Lux#2\n"
                "Resolves https://github.com/Owner/Lux/issues/3\n")
        self.assertEqual(closed_issues(body, REPO), [1, 2, 3])

    def test_repository_match_ignores_case(self):
        self.assertEqual(closed_issues("Fixes owner/lux#4", REPO), [4])

    def test_other_wording_and_repositories_do_not_close(self):
        body = ("Part of #5\nRefs #6\nCloses Other/Lux#7\nprefixes #8\n"
                "Closes https://github.com/Other/Lux/issues/9\nCloses #10abc\n"
                "Closes#11\n")
        self.assertEqual(closed_issues(body, REPO), [])

    def test_code_and_comments_do_not_close(self):
        body = "`Closes #1`\n```\nFixes #2\n```\n<!-- Resolves #3 -->\nCloses #4"
        self.assertEqual(closed_issues(body, REPO), [4])

    def test_missing_body_closes_nothing(self):
        self.assertEqual(closed_issues(None, REPO), [])


class PromotionBodyTest(unittest.TestCase):
    def test_lists_pulls_in_order_and_every_closed_issue_once(self):
        pulls = [
            {"number": 30, "title": "Fix seeking ", "body": "Closes #12\nFixes #11"},
            {"number": 21, "title": "Add captions", "body": "Closes #12\nPart of #9"},
        ]
        body = promotion_body(pulls, REPO)
        self.assertIn("## Pull requests (2)\n\n- #21 Add captions\n- #30 Fix seeking\n", body)
        self.assertIn("## Issues\n\nCloses #11\nCloses #12\n", body)
        self.assertNotIn("#9", body)

    def test_a_pull_request_never_closes_another_promoted_pull_request(self):
        pulls = [{"number": 3, "title": "A", "body": "Fixes #4"},
                 {"number": 4, "title": "B", "body": ""}]
        self.assertNotIn("Closes #4", promotion_body(pulls, REPO))

    def test_empty_promotion_says_so(self):
        body = promotion_body([], REPO)
        self.assertIn("No pull requests have merged", body)
        self.assertNotIn("Closes", body)


class PromotedPullsTest(unittest.TestCase):
    def test_keeps_only_pulls_whose_merge_commit_is_pending(self):
        pulls = [{"number": 1, "mergeCommit": {"oid": "a"}},
                 {"number": 2, "mergeCommit": {"oid": "b"}},
                 {"number": 3, "mergeCommit": None}]
        self.assertEqual([pull["number"] for pull in promoted_pulls(pulls, ["b", "c"])], [2])


class MainTest(unittest.TestCase):
    def test_prints_the_body_without_publishing(self):
        pulls = [{"number": 8, "title": "T", "body": "Closes #2", "mergeCommit": {"oid": "x"}}]
        with mock.patch.object(promotion_pr, "pending_commits", return_value=["x"]), \
                mock.patch.object(promotion_pr, "merged_pulls", return_value=pulls), \
                mock.patch.object(promotion_pr, "publish") as publish, \
                mock.patch("sys.stdout") as stdout:
            self.assertEqual(promotion_pr.main(["--repo", REPO]), 0)
        publish.assert_not_called()
        written = "".join(call.args[0] for call in stdout.write.call_args_list)
        self.assertIn("Closes #2", written)

    def test_refuses_to_publish_an_empty_promotion(self):
        with mock.patch.object(promotion_pr, "pending_commits", return_value=[]), \
                mock.patch.object(promotion_pr, "merged_pulls", return_value=[]), \
                mock.patch.object(promotion_pr, "publish") as publish, \
                mock.patch("sys.stderr"):
            self.assertEqual(promotion_pr.main([
                "--repo", REPO, "--head", "promote/m1", "--publish"]), 1)
        publish.assert_not_called()

    def test_refuses_to_publish_from_staging_or_into_another_base(self):
        for arguments in ([], ["--head", "feature/issue-1"],
                          ["--head", "promote/m1", "--base", "staging"]):
            with self.subTest(arguments=arguments), \
                    mock.patch.object(promotion_pr, "run") as run, \
                    mock.patch("sys.stderr"), self.assertRaisesRegex(SystemExit, "2"):
                promotion_pr.main(["--repo", REPO, "--publish", *arguments])
            run.assert_not_called()

    def test_snapshot_body_excludes_pulls_merged_after_the_cut(self):
        calls = []

        def fake_run(command):
            calls.append(command)
            if command[:2] == ["git", "rev-list"]:
                return "included\n"
            if command[:3] == ["gh", "pr", "list"]:
                return ('[{"number": 8, "title": "T", "body": "Closes #2", '
                        '"mergeCommit": {"oid": "included"}}, '
                        '{"number": 9, "title": "Next", "body": "Closes #3", '
                        '"mergeCommit": {"oid": "later"}}]')
            return ""

        with mock.patch.object(promotion_pr, "run", side_effect=fake_run), \
                mock.patch.object(promotion_pr, "publish") as publish, mock.patch("sys.stdout"):
            self.assertEqual(promotion_pr.main([
                "--repo", REPO, "--head", "promote/m1", "--publish"]), 0)

        self.assertIn(["git", "merge-base", "--is-ancestor", "origin/promote/m1",
                       "origin/staging"], calls)
        self.assertIn(["git", "rev-list", "origin/main..origin/promote/m1"], calls)
        self.assertIn("--base", calls[-1])
        self.assertEqual(calls[-1][calls[-1].index("--base") + 1], "staging")
        repository, base, head, body = publish.call_args.args
        self.assertEqual((repository, base, head), (REPO, "main", "promote/m1"))
        self.assertIn("Closes #2", body)
        self.assertNotIn("Closes #3", body)

    def test_rejects_a_snapshot_with_unintegrated_commits(self):
        def fake_run(command):
            if command[:2] == ["git", "fetch"]:
                return ""
            if command[:2] == ["git", "merge-base"]:
                raise subprocess.CalledProcessError(1, command)
            self.fail(f"Unexpected command after ancestor check: {command}")

        with mock.patch.object(promotion_pr, "run", side_effect=fake_run), \
                mock.patch("sys.stderr") as stderr, self.assertRaisesRegex(SystemExit, "2"):
            promotion_pr.main(["--repo", REPO, "--head", "promote/m1", "--publish"])
        written = "".join(call.args[0] for call in stderr.write.call_args_list)
        self.assertIn("promote/m1 is not a snapshot of staging.", written)

    def test_publish_updates_an_open_promotion(self):
        calls = []

        def fake_run(command):
            calls.append(command)
            return '[{"number": 77}]' if command[:3] == ["gh", "pr", "list"] else ""

        with mock.patch.object(promotion_pr, "run", side_effect=fake_run):
            self.assertEqual(promotion_pr.publish(REPO, "main", "promote/m1", "body"),
                             "Updated #77")
        self.assertEqual(calls[-1][:4], ["gh", "pr", "edit", "77"])

    def test_publish_opens_a_promotion_when_none_is_open(self):
        calls = []

        def fake_run(command):
            calls.append(command)
            return "[]" if command[:3] == ["gh", "pr", "list"] else "https://example/pr/1\n"

        with mock.patch.object(promotion_pr, "run", side_effect=fake_run):
            self.assertEqual(promotion_pr.publish(REPO, "main", "promote/m1", "body"),
                             "https://example/pr/1")
        self.assertEqual(calls[-1][:3], ["gh", "pr", "create"])
        self.assertIn(promotion_pr.TITLE, calls[-1])


if __name__ == "__main__":
    unittest.main()
