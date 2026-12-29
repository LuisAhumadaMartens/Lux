import unittest

from main_failures import job_patterns, shared_failures
from require_ci_jobs import validation_error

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
"""


class MainFailuresTest(unittest.TestCase):
    def job(self, name, conclusion="failure", failed_step="Run tests"):
        steps = [{"name": failed_step, "conclusion": "failure"}] if failed_step else []
        return {"name": name, "conclusion": conclusion, "steps": steps}

    def test_maps_shared_failures_to_job_ids(self):
        shared = [self.job("WebAssembly builds and loader smoke"),
                  self.job("Check C++ lint and feature policy (2)"),
                  self.job("Documentation site / Build and check the site"),
                  self.job("format"),
                  self.job("Linux x64 Clang 21")]
        self.assertEqual(shared_failures(job_patterns(WORKFLOW), shared, shared),
                         ["build", "format", "site", "tidy", "wasm"])

    def test_full_gcc_job_does_not_waive_reduced_gcc_failure(self):
        main = [self.job("Linux x64 GCC 15")]
        pr = [self.job("Linux x64 GCC 15 (pull request)")]
        self.assertEqual(shared_failures(job_patterns(WORKFLOW), main, pr), [])

    def test_new_matrix_and_reusable_jobs_remain_blocking(self):
        known = [self.job("Check C++ lint and feature policy (2)"),
                 self.job("Documentation site / Build and check the site")]
        pr = known + [self.job("Check C++ lint and feature policy (1)"),
                      self.job("Documentation site / Build the playback engine")]
        self.assertEqual(shared_failures(job_patterns(WORKFLOW), known, pr), [])

    def test_cancelled_reusable_jobs_remain_blocking(self):
        known = [self.job("Documentation site / Build and check the site")]
        pr = known + [self.job("Documentation site / Build the playback engine", "cancelled")]
        self.assertEqual(shared_failures(job_patterns(WORKFLOW), known, pr), [])

    def test_new_step_failure_in_the_same_job_remains_blocking(self):
        main = [self.job("WebAssembly builds and loader smoke")]
        pr = [self.job("WebAssembly builds and loader smoke", failed_step="Build")]
        self.assertEqual(shared_failures(job_patterns(WORKFLOW), main, pr), [])

    def test_failure_without_a_failed_step_remains_blocking(self):
        jobs = [self.job("WebAssembly builds and loader smoke", failed_step=None)]
        self.assertEqual(shared_failures(job_patterns(WORKFLOW), jobs, jobs), [])

    def test_build_and_fuzz_jobs_do_not_overlap(self):
        jobs = [self.job("Linux x64 Clang 21 libFuzzer smoke")]
        self.assertEqual(shared_failures(job_patterns(WORKFLOW), jobs, jobs), ["fuzz"])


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
