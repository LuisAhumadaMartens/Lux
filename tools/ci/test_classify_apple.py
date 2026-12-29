import unittest
from contextlib import redirect_stdout
from io import StringIO
from unittest.mock import patch

from classify_apple import main, run_apple_jobs


class ClassifyAppleTest(unittest.TestCase):
    def test_pull_requests_use_the_base_branch_or_full_ci_label(self):
        for base, labels, expected in (
            ("staging", [], False),
            ("staging", ["area:build", "full-ci-later"], False),
            ("staging", ["area:build", "full-ci"], True),
            ("main", [], True),
            ("main", ["area:build"], True),
        ):
            with self.subTest(base=base, labels=labels):
                self.assertEqual(run_apple_jobs("pull_request", base, labels), expected)

    def test_other_workflow_triggers_select_the_apple_jobs(self):
        for event in ("push", "schedule", "workflow_dispatch"):
            with self.subTest(event=event):
                self.assertTrue(run_apple_jobs(event, "", []))

    def test_gate_output_matches_the_workflow_environment(self):
        for event, base, labels, expected in (
            ("pull_request", "staging", "[]", "run=false\n"),
            ("pull_request", "staging", '["full-ci"]', "run=true\n"),
            ("pull_request", "main", "[]", "run=true\n"),
            ("push", "", "null", "run=true\n"),
        ):
            with self.subTest(event=event, base=base, labels=labels):
                output = StringIO()
                with patch.dict("os.environ", EVENT=event, BASE_REF=base,
                                PR_LABELS=labels), redirect_stdout(output):
                    main()
                self.assertEqual(output.getvalue(), expected)


if __name__ == "__main__":
    unittest.main()
