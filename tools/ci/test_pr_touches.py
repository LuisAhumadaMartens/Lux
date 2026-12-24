import io
import unittest
from contextlib import redirect_stdout
from unittest import mock

from pr_touches import main, touches


class PrTouchesTest(unittest.TestCase):
    patterns = (".github/workflows/fuzz-continuous.yml", "test/fuzz/**", "tools/ci/fuzz_*.py")

    def test_dedicated_paths_select_the_workflow(self):
        for path in (".github/workflows/fuzz-continuous.yml", "test/fuzz/demux/mp4.cc",
                     "tools/ci/fuzz_batch.py"):
            with self.subTest(path=path):
                self.assertTrue(touches(["docs/process.md", path], self.patterns))

    def test_shared_source_paths_do_not_select_the_workflow(self):
        self.assertFalse(touches(["umbra/demux/mp4.cc", "penumbra/web/engine.cc",
                                  "cmake/LuxToolchain.cmake", "tools/ci/fuzz.json",
                                  "test/fuzzy/a.cc"], self.patterns))

    def test_an_unknown_change_list_selects_the_workflow(self):
        self.assertTrue(touches(None, self.patterns))
        self.assertTrue(touches([], self.patterns))

    def test_main_prints_a_github_output_line(self):
        output = io.StringIO()
        with mock.patch("pr_touches.changed_files", return_value=["umbra/a.cc"]), \
                redirect_stdout(output):
            self.assertEqual(main(["pr_touches.py", *self.patterns]), 0)
        self.assertEqual(output.getvalue(), "run=false\n")

    def test_main_requires_patterns(self):
        with mock.patch("sys.stderr", io.StringIO()):
            self.assertEqual(main(["pr_touches.py"]), 2)


if __name__ == "__main__":
    unittest.main()
