import unittest

from main_failures import failed_job_ids, job_names, job_prefixes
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
"""


class MainFailuresTest(unittest.TestCase):
    def test_maps_failed_job_names_to_job_ids(self):
        prefixes = job_prefixes(job_names(WORKFLOW))
        failed = ["WebAssembly builds and loader smoke",
                  "Check C++ lint and feature policy (2)",
                  "Documentation site / Build and check the site",
                  "Linux x64 GCC 15"]
        self.assertEqual(failed_job_ids(prefixes, failed),
                         ["gcc-pull-request", "site", "tidy", "wasm"])

    def test_ignores_unrelated_and_similar_names(self):
        prefixes = job_prefixes(job_names(WORKFLOW))
        self.assertEqual(failed_job_ids(prefixes, ["WebAssembly", "format check"]), [])
        self.assertEqual(failed_job_ids(prefixes, ["format"]), ["format"])


class KnownMainFailureTest(unittest.TestCase):
    def needs(self, wasm):
        flags = {"full_ci": "false", "desktop_pressure": "false", "cxx": "false",
                 "tokens": "false", "site": "false", "shaders": "false",
                 "parser_perf": "false", "av_sync": "false", "wasm": "false",
                 "cpp_reference": "false", "gcc": "false"}
        names = ("changes", "actionlint", "attribution", "settings", "conformance",
                 "compatibility")
        needs = {name: {"result": "success"} for name in names}
        needs["changes"]["outputs"] = flags
        for name in ("licence", "conformance-remote", "format", "tokens",
                     "tokens_swift", "tokens_validate", "themes_official", "prose",
                     "site", "shaders", "parser-instructions", "tidy", "build",
                     "sanitizers", "fuzz", "windows", "av_sync", "cpp-reference",
                     "gcc-pull-request"):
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
