import unittest

from require_ci_jobs import validation_error


ALWAYS = {"changes", "actionlint", "attribution", "settings", "conformance",
          "compatibility"}
CHEAP = {"format", "tokens", "tokens_swift", "tokens_validate", "themes_official", "prose",
         "site", "shaders", "parser-instructions"}
FULL = {"tidy", "build", "fuzz", "cpp-reference", "licence",
        "conformance-remote"}
SCHEDULED = {"av_sync", "sanitizers"}
NIGHTLY = {"scheduled-playback", "windows"}
WASM = {"wasm"}
REDUCED = {"gcc-pull-request", "macos-pull-request"}
FLAGS = ("cxx", "av_sync", "wasm", "cpp_reference", "tokens", "site", "shaders",
         "parser_perf", "gcc")


def needs_for(required, full, paths, **flags):
    needs = {name: {"result": "success" if name in required else "skipped"}
             for name in ALWAYS | CHEAP | FULL | SCHEDULED | NIGHTLY | WASM | REDUCED}
    outputs = {flag: paths for flag in FLAGS}
    outputs.update(flags)
    outputs["full_ci"] = full
    outputs.setdefault("desktop_pressure", "false")
    outputs.setdefault("windows_freetype", "false")
    needs["changes"]["outputs"] = outputs
    return needs


SCENARIOS = (
    ("staging, native change", "pull_request", "false", "true",
     ALWAYS | CHEAP | REDUCED | WASM),
    ("staging, documentation only", "pull_request", "false", "false", ALWAYS | WASM),
    ("promotion, native change", "pull_request", "true", "true",
     ALWAYS | CHEAP | FULL | WASM),
    ("promotion, documentation only", "pull_request", "true", "false",
     ALWAYS | WASM | {"licence", "conformance-remote"}),
    ("main push", "push", "true", "true", ALWAYS | CHEAP | FULL | WASM | SCHEDULED),
    ("nightly", "schedule", "true", "true",
     ALWAYS | CHEAP | FULL | WASM | SCHEDULED | NIGHTLY),
)


class RequiredJobsTest(unittest.TestCase):
    def test_gate_requires_exact_results_for_each_tier(self):
        for label, event, full, paths, required in SCENARIOS:
            needs = needs_for(required, full, paths)
            self.assertEqual(validation_error(needs, event), "", label)
            for name, job in needs.items():
                expected = job["result"]
                for result in ("success", "skipped", "failure", "cancelled", ""):
                    if result == expected:
                        continue
                    with self.subTest(scenario=label, job=name, result=result):
                        job["result"] = result
                        self.assertIn(name, validation_error(needs, event))
                job["result"] = expected

    def test_staging_pull_request_requires_both_reduced_native_builds(self):
        needs = needs_for(ALWAYS | CHEAP | REDUCED | WASM, "false", "true")
        for job in REDUCED:
            for result in ("failure", "skipped", "cancelled", ""):
                with self.subTest(job=job, result=result):
                    needs[job]["result"] = result
                    self.assertIn(job, validation_error(needs, "pull_request"))
            needs[job]["result"] = "success"

    def test_web_only_staging_pull_request_runs_only_the_web_checks(self):
        needs = needs_for(ALWAYS | WASM | {"format"}, "false", "false",
                          wasm="true", cxx="true")
        self.assertEqual(validation_error(needs, "pull_request"), "")

    def test_documentation_only_staging_pull_request_requires_wasm_reports(self):
        needs = needs_for(ALWAYS | WASM | {"prose", "site"}, "false", "false", site="true")
        self.assertEqual(validation_error(needs, "pull_request"), "")
        needs["wasm"]["result"] = "skipped"
        self.assertIn("wasm", validation_error(needs, "pull_request"))
        self.assertEqual(validation_error(needs, "push"), "")

    def test_promotion_pull_request_requires_wasm_for_unrelated_paths(self):
        needs = needs_for(ALWAYS | WASM | {"licence", "conformance-remote"}, "true", "false")
        for result in ("failure", "skipped", "cancelled"):
            with self.subTest(result=result):
                needs["wasm"]["result"] = result
                self.assertIn("wasm", validation_error(needs, "pull_request"))

    def test_av_sync_capture_never_runs_on_a_pull_request(self):
        needs = needs_for(ALWAYS | CHEAP | FULL | WASM, "true", "true")
        self.assertEqual(validation_error(needs, "pull_request"), "")
        needs["av_sync"]["result"] = "success"
        self.assertIn("av_sync", validation_error(needs, "pull_request"))

    def test_invalid_policy_or_classification_fails_closed(self):
        for flag in ("full_ci", "desktop_pressure", "windows_freetype", *FLAGS):
            for invalid in ("", "yes", None):
                with self.subTest(flag=flag, invalid=invalid):
                    needs = needs_for(ALWAYS | CHEAP, "false", "true")
                    needs["changes"]["outputs"][flag] = invalid
                    self.assertIn(flag, validation_error(needs, "pull_request"))

    def test_missing_job_result_fails_closed(self):
        for job in ("format", "build", "macos-pull-request"):
            with self.subTest(job=job):
                needs = needs_for(ALWAYS | CHEAP | REDUCED | WASM, "false", "true")
                del needs[job]
                self.assertIn(job, validation_error(needs, "pull_request"))

    def test_job_without_a_policy_fails_closed(self):
        needs = needs_for(ALWAYS | CHEAP, "false", "true")
        needs["new-job"] = {"result": "failure"}
        self.assertIn("new-job", validation_error(needs, "pull_request"))

    def test_nightly_jobs_run_only_on_nightly_events(self):
        for event in ("push", "pull_request", "schedule", "workflow_dispatch"):
            required = ALWAYS | CHEAP | FULL | WASM
            if event != "pull_request":
                required |= SCHEDULED
            if event in ("schedule", "workflow_dispatch"):
                required |= NIGHTLY
            needs = needs_for(required, "true", "true")
            with self.subTest(event=event):
                self.assertEqual(validation_error(needs, event), "")
            for job in NIGHTLY:
                for result in ("failure", "cancelled"):
                    with self.subTest(event=event, job=job, result=result):
                        needs[job]["result"] = result
                        self.assertIn(job, validation_error(needs, event))
                needs[job]["result"] = "success" if job in required else "skipped"

    def test_windows_checks_required_for_pressure_reader_and_freetype(self):
        required = ALWAYS | CHEAP | REDUCED | WASM | {"windows"}
        for flag in ("desktop_pressure", "windows_freetype"):
            needs = needs_for(required, "false", "true", **{flag: "true"})
            with self.subTest(flag=flag):
                self.assertEqual(validation_error(needs, "pull_request"), "")
            for result in ("failure", "skipped", "cancelled"):
                with self.subTest(flag=flag, result=result):
                    needs["windows"]["result"] = result
                    self.assertIn("windows", validation_error(needs, "pull_request"))

    def test_failure_shared_with_main_does_not_block_a_pull_request(self):
        needs = needs_for(ALWAYS | CHEAP | FULL | WASM, "true", "true")
        needs["tidy"]["result"] = "failure"
        self.assertEqual(validation_error(needs, "pull_request", {"tidy"}), "")
        self.assertIn("tidy", validation_error(needs, "pull_request"))
        needs["av_sync"]["result"] = "success"
        self.assertIn("tidy", validation_error(needs, "push", {"tidy"}))


if __name__ == "__main__":
    unittest.main()
