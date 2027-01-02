import json
import os
import pathlib
import subprocess
import tempfile
import unittest
from unittest import mock

import check_repository_casing as check

STALE = "LuisAhumadaMartens" + "/lux"
LINK = f"See https://github.com/{STALE}/issues/1.\n"
FIXED = f"See https://github.com/{check.CANONICAL}/issues/1.\n"


class PatternTest(unittest.TestCase):
    def test_old_casing_is_found_wherever_the_repository_ends(self):
        for suffix in ("", "/issues/1", ".git", ")", '"', "#readme"):
            with self.subTest(suffix=suffix):
                self.assertIsNotNone(check.STALE.search(STALE + suffix))

    def test_canonical_casing_and_other_names_pass(self):
        owner = check.OWNER
        for text in (check.CANONICAL, owner + "/lux-theme-template", owner + "/luxury",
                     owner.lower() + "/lux"):
            with self.subTest(text=text):
                self.assertIsNone(check.STALE.search(text))


class DiffTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)
        self.git("init", "--quiet", "--initial-branch=main")
        self.git("config", "user.name", "Ada Lovelace")
        self.git("config", "user.email", "ada@example.org")
        self.git("config", "commit.gpgsign", "false")

    def git(self, *arguments):
        return subprocess.run(["git", *arguments], check=True, capture_output=True, text=True,
                              cwd=self.root).stdout.strip()

    def commit(self, files):
        for name, text in files.items():
            (self.root / name).write_text(text, encoding="utf-8")
        self.git("add", "--all")
        self.git("commit", "--quiet", "--message", "Change files")
        return self.git("rev-parse", "HEAD")

    def found(self, base, head):
        return check.violations(check.read_diff(base, head, cwd=self.root))

    def test_added_lines_are_reported_with_their_file_and_line(self):
        base = self.commit({"a.md": "one\ntwo\nthree\n"})
        head = self.commit({"a.md": "one\n" + LINK + "two\nthree\n" + LINK,
                            "with space.md": LINK})
        self.assertEqual(self.found(base, head),
                         [("a.md", 2), ("a.md", 5), ("with space.md", 1)])

    def test_untouched_and_removed_lines_pass(self):
        base = self.commit({"a.md": LINK + "two\n", "b.md": LINK})
        head = self.commit({"a.md": LINK + "three\n", "b.md": FIXED})
        self.assertEqual(self.found(base, head), [])

    def test_content_that_looks_like_a_diff_header_is_still_a_line(self):
        base = self.commit({"a.md": "one\n"})
        head = self.commit({"a.md": "one\n++ b/other.md " + STALE + "\n" + LINK})
        self.assertEqual(self.found(base, head), [("a.md", 2), ("a.md", 3)])

    def test_lines_the_base_branch_gained_are_not_attributed_to_the_pull_request(self):
        self.commit({"a.md": "one\n"})
        self.git("switch", "--quiet", "--create", "topic")
        head = self.commit({"b.md": "two\n"})
        self.git("switch", "--quiet", "main")
        base = self.commit({"c.md": LINK})
        self.assertEqual(self.found(base, head), [])

    def run_main(self, base, head, event_name="pull_request"):
        event = self.root / "event.json"
        event.write_text(json.dumps({"pull_request": {"base": {"sha": base},
                                                      "head": {"sha": head}}}),
                         encoding="utf-8")
        environment = {"GITHUB_EVENT_NAME": event_name, "GITHUB_EVENT_PATH": str(event)}
        previous = os.getcwd()
        os.chdir(self.root)
        try:
            with mock.patch.dict(os.environ, environment):
                return check.main()
        finally:
            os.chdir(previous)

    def test_main_fails_only_for_a_pull_request_that_adds_the_old_casing(self):
        base = self.commit({"a.md": "one\n"})
        clean = self.commit({"a.md": FIXED})
        stale = self.commit({"a.md": LINK})
        self.assertEqual(self.run_main(base, clean), 0)
        self.assertEqual(self.run_main(base, stale), 1)
        self.assertEqual(self.run_main(base, stale, event_name="push"), 0)


if __name__ == "__main__":
    unittest.main()
