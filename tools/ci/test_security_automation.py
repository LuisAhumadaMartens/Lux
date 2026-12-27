import json
import pathlib
import re
import unittest

import yaml

ROOT = pathlib.Path(__file__).resolve().parents[2]
CODEQL = "github/codeql-action/"
ANALYSIS_PERMISSIONS = {"contents": "read", "security-events": "write"}
MAIN_GROUPS = {
    "codeql.yml": "github.event_name == 'push' && format('main-{0}', github.sha)",
}


def load(path):
    return yaml.load((ROOT / path).read_text(), Loader=yaml.BaseLoader)


def steps_using(job, prefix):
    return [step for step in job.get("steps", [])
            if step.get("uses", "").startswith(prefix)]


def step_named(job, name):
    return next(step for step in job["steps"] if step.get("name") == name)


def step_index(job, predicate):
    return next(index for index, step in enumerate(job["steps"])
                if predicate(step))


class CodeqlWorkflowTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.workflow = load(".github/workflows/codeql.yml")
        cls.jobs = cls.workflow["jobs"]
        cls.ci = load(".github/workflows/ci.yml")["jobs"]
        cls.gcc = next(entry for entry in cls.ci["build"]["strategy"]["matrix"]["include"]
                       if entry["id"] == "linux-gcc")

    def test_runs_on_pull_requests_main_schedule_and_demand(self):
        triggers = self.workflow["on"]
        self.assertCountEqual(triggers["pull_request"]["types"],
                              ["opened", "synchronize", "reopened"])
        self.assertNotIn("pull_request_target", triggers)
        self.assertEqual(triggers["push"], {"branches": ["main"]})
        self.assertEqual(len(triggers["schedule"]), 1)
        self.assertEqual(len(triggers["schedule"][0]["cron"].split()), 5)
        self.assertIn("workflow_dispatch", triggers)
        self.assertEqual(self.workflow["concurrency"]["group"],
                         "codeql-${{ github.event.pull_request.number && "
                         "format('pr-{0}', github.event.pull_request.number) || "
                         "github.event_name == 'push' && format('main-{0}', github.sha) || "
                         "format('run-{0}', github.run_id) }}")
        self.assertEqual(self.workflow["concurrency"]["cancel-in-progress"],
                         "${{ github.event_name == 'pull_request' }}")

    def test_only_analysis_jobs_may_upload_results(self):
        self.assertEqual(self.workflow["permissions"], {"contents": "read"})
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                if steps_using(job, CODEQL):
                    self.assertEqual(job["permissions"], ANALYSIS_PERMISSIONS)
                elif name == "duplicate-schedule":
                    self.assertEqual(job["permissions"], {"actions": "write", "contents": "read"})
                else:
                    self.assertNotIn("permissions", job)

    def test_checkouts_do_not_persist_credentials(self):
        for name, job in self.jobs.items():
            for step in steps_using(job, "actions/checkout@"):
                with self.subTest(job=name, step=step.get("name")):
                    self.assertEqual(step["with"]["persist-credentials"], "false")

    def test_codeql_actions_share_one_full_commit_pin(self):
        references = [step["uses"] for job in self.jobs.values()
                      for step in steps_using(job, CODEQL)]
        self.assertEqual(len(references), 6)
        for reference in references:
            self.assertRegex(
                reference, r"\Agithub/codeql-action/(init|analyze)@[0-9a-f]{40}\Z")
        self.assertEqual(len({reference.split("@")[1] for reference in references}), 1)

    def test_languages_build_modes_suite_and_categories(self):
        expected = {
            "scripts": ("${{ matrix.language }}", "none"),
            "cxx-pull-request": ("c-cpp", "none"),
            "cxx": ("c-cpp", "manual"),
        }
        for name, (language, mode) in expected.items():
            with self.subTest(job=name):
                job = self.jobs[name]
                (init,) = steps_using(job, CODEQL + "init@")
                (analyze,) = steps_using(job, CODEQL + "analyze@")
                self.assertEqual(init["with"]["languages"], language)
                self.assertEqual(init["with"]["build-mode"], mode)
                self.assertEqual(init["with"]["queries"], "security-extended")
                self.assertEqual(init["with"]["trap-caching"], "false")
                self.assertEqual(init["with"]["dependency-caching"], "false")
                self.assertEqual(analyze["with"]["category"], f"/language:{language}")

    def test_cxx_dependencies_are_installed_before_tracing(self):
        job = self.jobs["cxx"]
        configure = step_index(job, lambda step: "cmake --preset" in step.get("run", ""))
        init = step_index(job, lambda step: step.get("uses", "").startswith(CODEQL + "init@"))
        build = step_index(job, lambda step: "cmake --build" in step.get("run", ""))
        analyze = step_index(
            job, lambda step: step.get("uses", "").startswith(CODEQL + "analyze@"))
        self.assertLess(configure, init)
        self.assertLess(init, build)
        self.assertLess(build, analyze)
        self.assertEqual(
            job["steps"][configure]["run"],
            'cmake --preset debug -B "$LUX_CODEQL_BUILD_DIR" -DLUX_BUILD_UI=ON -DCMAKE_CXX_SCAN_FOR_MODULES=OFF')
        self.assertEqual(job["steps"][build]["run"],
                         'cmake --build "$LUX_CODEQL_BUILD_DIR"')

    def test_cxx_build_tree_is_outside_the_analyzed_source_root(self):
        job = self.jobs["cxx"]
        (checkout, _) = steps_using(job, "actions/checkout@")
        (init,) = steps_using(job, CODEQL + "init@")
        (analyze,) = steps_using(job, CODEQL + "analyze@")
        self.assertEqual(checkout["with"]["path"], "src")
        self.assertEqual(init["with"]["source-root"], "src")
        self.assertEqual(analyze["with"]["checkout_path"], "${{ github.workspace }}/src")
        build_dir = job["env"]["LUX_CODEQL_BUILD_DIR"]
        self.assertTrue(build_dir.startswith("${{ github.workspace }}/"))
        self.assertNotIn(build_dir.split("/")[1], {"src", "vcpkg", "vcpkg-cache"})

    def test_cxx_restores_the_linux_gcc_cache_without_saving_it(self):
        job = self.jobs["cxx"]
        build = self.ci["build"]
        self.assertEqual(steps_using(job, "actions/cache/save@"), [])
        (restore,) = steps_using(job, "actions/cache/restore@")
        source = step_named(build, "Restore the vcpkg binary cache")

        def expand(text):
            return (text.replace("${{ matrix.id }}", self.gcc["id"])
                    .replace("${{ matrix.triplet }}", self.gcc["triplet"]))

        for field in ("path", "key", "restore-keys"):
            with self.subTest(field=field):
                self.assertEqual(restore["with"][field], expand(source["with"][field]))
        self.assertEqual(job["env"]["CC"], self.gcc["cc"])
        self.assertEqual(job["env"]["CXX"], self.gcc["cxx"])
        self.assertEqual(job["runs-on"], self.gcc["runner"])
        for variable in ("VCPKG_ROOT", "VCPKG_BINARY_SOURCES", "VCPKG_DISABLE_METRICS"):
            with self.subTest(variable=variable):
                self.assertEqual(job["env"][variable], build["env"][variable])

    def test_main_runs_the_build_and_pull_requests_run_every_language_without_one(self):
        main_only = "github.event_name != 'pull_request' && github.ref == 'refs/heads/main'"
        same_repository = ("github.event_name == 'pull_request' && "
                           "github.event.pull_request.head.repo.full_name == github.repository")
        self.assertEqual(self.jobs["cxx"]["if"], main_only)
        self.assertEqual(self.jobs["cxx-pull-request"]["if"], same_repository)
        self.assertEqual(" ".join(self.jobs["scripts"]["if"].split()),
                         f"({same_repository}) || ({main_only})")
        self.assertNotIn("changes", self.jobs)
        for name, job in self.jobs.items():
            with self.subTest(job=name):
                self.assertNotIn("needs", job)

    def test_script_languages_are_analysed_on_every_event(self):
        job = self.jobs["scripts"]
        languages = [entry["language"] for entry in job["strategy"]["matrix"]["include"]]
        self.assertEqual(languages, ["actions", "javascript-typescript", "python"])
        self.assertEqual(job["strategy"]["fail-fast"], "false")

    def test_pull_requests_analyse_cpp_without_a_build_under_the_main_category(self):
        job = self.jobs["cxx-pull-request"]
        (init,) = steps_using(job, CODEQL + "init@")
        (analyze,) = steps_using(job, CODEQL + "analyze@")
        self.assertEqual(init["with"]["languages"], "c-cpp")
        self.assertEqual(init["with"]["build-mode"], "none")
        self.assertEqual(init["with"]["queries"], "security-extended")
        self.assertEqual(analyze["with"]["category"], self.jobs["cxx"]["steps"][-1]["with"]["category"])
        self.assertEqual(steps_using(job, "actions/cache"), [])
        for step in job["steps"]:
            self.assertNotIn("cmake", step.get("run", ""))


PUBLIC_TOKEN = "${{ github.token }}"
PUBLIC_TOKEN_WORKFLOW = "dependency-scan.yml"
HEALTH_JOB = ("main-health.yml", "report")
REPORT_JOB = ("daily-report.yml", "report")
HEALTH_TOKEN = "${{ secrets.MAIN_HEALTH_TOKEN || github.token }}"
SAFE_REFS = (
    re.compile(r"[0-9a-f]{40}"),
    re.compile(r"\$\{\{ github\.event\.pull_request\.base\.sha \}\}"),
)


class WorkflowTrustBoundaryTest(unittest.TestCase):
    workflows = tuple(sorted(path.name for path in (ROOT / ".github/workflows").glob("*.yml")))

    def test_every_workflow_is_covered(self):
        self.assertIn("dependency-scan.yml", self.workflows)
        self.assertEqual(len(self.workflows),
                         len(list((ROOT / ".github/workflows").glob("*.y*ml"))))

    def test_no_workflow_runs_privileged_triggers_on_pull_request_code(self):
        for name in self.workflows:
            with self.subTest(workflow=name):
                triggers = load(f".github/workflows/{name}")["on"]
                self.assertNotIn("pull_request_target", triggers)
                if name == HEALTH_JOB[0]:
                    self.assertEqual(triggers["workflow_run"]["branches"], ["main"])
                    self.assertEqual(triggers["workflow_run"]["types"], ["completed"])
                else:
                    self.assertNotIn("workflow_run", triggers)

    def test_pull_request_and_push_workflows_declare_the_queue_policy(self):
        for name in self.workflows:
            triggers = load(f".github/workflows/{name}")["on"]
            if not {"push", "pull_request"} & set(triggers) or name == "cancel-closed-pr.yml":
                continue
            concurrency = load(f".github/workflows/{name}").get("concurrency", {})
            with self.subTest(workflow=name):
                self.assertIn("github.event.pull_request.number", concurrency.get("group", ""))
                self.assertIn(MAIN_GROUPS.get(name, "github.event_name == 'push' && 'main'"),
                              concurrency["group"])
                self.assertIn("github.run_id", concurrency["group"])
                self.assertEqual(concurrency["cancel-in-progress"],
                                 "${{ github.event_name == 'pull_request' }}")
                self.assertEqual(triggers["push"]["branches"], ["main"])

    def test_dependency_scan_ignores_unrelated_workflow_edits(self):
        triggers = load(".github/workflows/dependency-scan.yml")["on"]
        for event in ("pull_request", "push"):
            with self.subTest(event=event):
                self.assertNotIn(".github/workflows/**", triggers[event]["paths"])
                self.assertIn(".github/workflows/dependency-scan.yml", triggers[event]["paths"])
        self.assertTrue(triggers["schedule"])

    def test_checkout_refs_never_come_from_step_outputs_or_pull_request_heads(self):
        for name in self.workflows:
            workflow = load(f".github/workflows/{name}")
            for job_name, job in workflow["jobs"].items():
                for step in steps_using(job, "actions/checkout@"):
                    ref = step.get("with", {}).get("ref")
                    with self.subTest(workflow=name, job=job_name, step=step.get("name")):
                        if ref is not None:
                            self.assertTrue(any(safe.fullmatch(ref) for safe in SAFE_REFS), ref)

    def test_checkouts_hold_no_credentials(self):
        for name in self.workflows:
            workflow = load(f".github/workflows/{name}")
            for job_name, job in workflow["jobs"].items():
                for step in job.get("steps", []):
                    with self.subTest(workflow=name, job=job_name, step=step.get("name")):
                        if step.get("uses", "").startswith("actions/checkout@"):
                            self.assertEqual(step["with"]["persist-credentials"], "false")
                            self.assertNotIn("token", step["with"])
                            self.assertNotIn("ssh-key", step["with"])

    def test_cache_writes_and_keys_are_confined(self):
        condition = ("github.event_name == 'push' && github.ref == 'refs/heads/main' "
                     "&& steps.cache.outputs.cache-hit != 'true'")
        allowed = re.compile(
            r"\$\{\{ (?:runner\.os|matrix\.(?:id|triplet)|"
            r"hashFiles\('[^']+'(?:, '[^']+')*\)) \}\}")
        for name in self.workflows:
            workflow = load(f".github/workflows/{name}")
            self.assertNotIn("pull_request_target", workflow["on"])
            for job_name, job in workflow["jobs"].items():
                restores = {step.get("id"): step for step in job.get("steps", [])
                            if step.get("uses", "").startswith("actions/cache/restore@")}
                for step in job.get("steps", []):
                    with self.subTest(workflow=name, job=job_name, step=step.get("name")):
                        action = step.get("uses", "")
                        if action and not action.startswith("./"):
                            self.assertRegex(action, r"^[^@]+@[0-9a-f]{40}$")
                        self.assertFalse(action.startswith("actions/cache@"))
                        if action.startswith("actions/cache/restore@"):
                            for field in ("key", "restore-keys"):
                                value = step["with"].get(field, "")
                                self.assertNotIn("${{", allowed.sub("", value))
                        if (action.startswith("actions/cache/save@")
                                and (name, step.get("name")) == CORPUS_SAVE):
                            self.assertEqual(step["if"], CORPUS_CONDITION)
                            self.assertEqual(step["with"]["key"],
                                             "fuzz-corpus-${{ github.run_id }}")
                            self.assertEqual(step["with"]["path"],
                                             restores["corpus"]["with"]["path"])
                        elif action.startswith("actions/cache/save@"):
                            self.assertEqual(step["if"], condition)
                            self.assertEqual(step["with"]["key"],
                                             "${{ steps.cache.outputs.cache-primary-key }}")
                            self.assertIn("cache", restores)
                            self.assertEqual(step["with"]["path"],
                                             restores["cache"]["with"]["path"])
                        if action.startswith("actions/setup-node@"):
                            self.assertEqual(step["with"]["package-manager-cache"], "false")

    def test_external_checkouts_are_fixed_to_the_manifest_baseline(self):
        baseline = load_manifest_baseline()
        for name in self.workflows:
            workflow = load(f".github/workflows/{name}")
            for job_name, job in workflow["jobs"].items():
                for step in steps_using(job, "actions/checkout@"):
                    with self.subTest(workflow=name, job=job_name):
                        options = step.get("with", {})
                        self.assertEqual(options.get("persist-credentials"), "false")
                        if options.get("repository") == "microsoft/vcpkg":
                            self.assertEqual(options.get("ref"), baseline)
                            self.assertTrue(any(
                                baseline in candidate.get("run", "")
                                and "builtin-baseline" in candidate.get("run", "")
                                for candidate in job["steps"]))

    def test_deploy_jobs_do_not_execute_pull_request_code(self):
        ci = load(".github/workflows/ci.yml")["jobs"]
        manual = load(".github/workflows/pages-deploy.yml")["jobs"]
        self.assertEqual(ci["deploy"]["if"],
                         "github.ref == 'refs/heads/main' && "
                         "(github.event_name == 'push' || github.event_name == 'workflow_dispatch')")
        self.assertEqual(manual["site"]["if"], "github.ref == 'refs/heads/main'")
        self.assertEqual(manual["deploy"]["if"], "github.ref == 'refs/heads/main'")
        for job in (ci["deploy"], manual["deploy"]):
            self.assertEqual(len(job["steps"]), 1)
            self.assertTrue(job["steps"][0]["uses"].startswith("actions/deploy-pages@"))

    def test_write_permissions_and_tokens_are_limited_to_trusted_jobs(self):
        privileged = {
            ("ci.yml", "deploy"), ("pages-deploy.yml", "deploy"),
            ("codeql.yml", "scripts"), ("codeql.yml", "cxx"), ("codeql.yml", "cxx-pull-request"),
            ("fuzz-continuous.yml", "report"), ("scorecard.yml", "analysis"),
            ("cancel-closed-pr.yml", "cancel"), ("ci.yml", "duplicate-schedule"),
            ("codeql.yml", "duplicate-schedule"), ("apple.yml", "duplicate-schedule"), ("android.yml", "duplicate-schedule"),
            ("release-themes.yml", "publish"), HEALTH_JOB,
        }
        token_jobs = {
            HEALTH_JOB: "github.ref == 'refs/heads/main'",
            REPORT_JOB: "github.ref == 'refs/heads/main'",
            ("pages.yml", "external-links"):
                "!cancelled() && needs.site.result == 'success' && "
                "github.event_name != 'pull_request' && github.ref == 'refs/heads/main' && "
                "(github.event_name == 'schedule' || inputs.external-links || "
                "(github.event_name == 'workflow_dispatch' && "
                "github.workflow_ref == format('{0}/.github/workflows/pages.yml@{1}', "
                "github.repository, github.ref)))",
            ("dependency-scan.yml", "ghsa-audit"): "github.event_name != 'pull_request'",
            ("ci.yml", "conformance-dashboard"):
                "always() && github.event_name == 'push' && github.ref == 'refs/heads/main' && "
                "needs.build.result != 'skipped'",
            ("pages.yml", "dashboard"): "inputs.include-dashboard",
            ("fuzz-continuous.yml", "report"):
                "always() && github.event_name == 'schedule' && "
                "needs.fuzz.outputs.findings == 'true'",
            ("cancel-closed-pr.yml", "cancel"): "github.event.action == 'closed'",
            ("ci.yml", "duplicate-schedule"): "github.event_name == 'schedule'",
            ("ci.yml", "ci-ok"): "always()",
            ("codeql.yml", "duplicate-schedule"): "github.event_name == 'schedule'",
            ("apple.yml", "duplicate-schedule"): "github.event_name == 'schedule'",
            ("android.yml", "duplicate-schedule"): "github.event_name == 'schedule'",
            ("release-themes.yml", "publish"): "github.event_name == 'release'",
        }
        secret_jobs = {
            ("ci.yml", "coverage"):
                "always() && needs.build.result != 'skipped' && "
                "needs.build.result != 'cancelled' && "
                "github.event.pull_request.head.repo.fork != true",
            REPORT_JOB: "github.ref == 'refs/heads/main'",
        }
        for name in self.workflows:
            workflow = load(f".github/workflows/{name}")
            self.assertEqual(workflow["permissions"], {"contents": "read"})
            for job_name, job in workflow["jobs"].items():
                with self.subTest(workflow=name, job=job_name):
                    has_write = "write" in job.get("permissions", {}).values()
                    self.assertEqual(has_write, (name, job_name) in privileged)
                    for step in job.get("steps", []):
                        text = str(step)
                        if (name, job_name) in (HEALTH_JOB, REPORT_JOB):
                            text = text.replace(HEALTH_TOKEN, "${{ github.token }}")
                        if "secrets." in text:
                            self.assertIn((name, job_name), secret_jobs)
                            if (name, job_name) == REPORT_JOB:
                                self.assertEqual(
                                    step["run"], "python3 tools/ci/daily_report.py "
                                                 "--repository \"$GITHUB_REPOSITORY\"")
                                self.assertNotIn("uses", step)
                            else:
                                self.assertTrue(
                                    step["uses"].startswith("codecov/codecov-action@"))
                            self.assertEqual(job["if"], secret_jobs[(name, job_name)])
                        if name == PUBLIC_TOKEN_WORKFLOW:
                            text = text.replace(PUBLIC_TOKEN, "")
                        if "github.token" in text:
                            if (name, job_name, step.get("id")) == ("ci.yml", "ci-ok", "main"):
                                self.assertEqual(job["permissions"], {"actions": "read", "contents": "read"})
                                self.assertEqual(step["if"], "github.event_name == 'pull_request'")
                                self.assertEqual(step["env"], {"GITHUB_TOKEN": PUBLIC_TOKEN})
                                self.assertNotIn("uses", step)
                                continue
                            self.assertIn((name, job_name), token_jobs)
                            self.assertEqual(job["if"], token_jobs[(name, job_name)])


CORPUS_SAVE = ("fuzz-continuous.yml", "Save the grown corpus")
CORPUS_CONDITION = ("always() && steps.plan.outputs.mode == 'batch' && "
                    "github.ref == 'refs/heads/main'")


def load_manifest_baseline():
    return json.loads((ROOT / "vcpkg.json").read_text())["builtin-baseline"]


class DependabotTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.config = load(".github/dependabot.yml")
        cls.updates = cls.config["updates"]
        cls.updates_by_key = {
            (update["package-ecosystem"], update["directory"]): update
            for update in cls.updates
        }
        labels = yaml.safe_load((ROOT / ".github/labels.yml").read_text())
        cls.labels = {label["name"] for label in labels}

    def test_updates_each_dependency_manifest_weekly(self):
        self.assertEqual(self.config["version"], "2")
        expected = {
            ("vcpkg", "/"),
            ("github-actions", "/"),
            ("npm", "/tools/design"),
            ("npm", "/tools/site"),
            ("npm", "/tools/web/types"),
            ("gradle", "/antumbra/android"),
            ("pip", "/tools/ci"),
        }
        self.assertEqual(len(self.updates_by_key), len(self.updates))
        self.assertEqual(set(self.updates_by_key), expected)
        for key, update in self.updates_by_key.items():
            with self.subTest(manifest=key):
                self.assertEqual(update["schedule"]["interval"], "weekly")
                self.assertEqual(update["schedule"]["day"], "monday")
                self.assertEqual(update["schedule"]["time"], "06:00")
                self.assertNotIn("versioning-strategy", update)

    def test_vcpkg_and_actions_updates_are_grouped(self):
        for key in (("vcpkg", "/"), ("github-actions", "/")):
            update = self.updates_by_key[key]
            with self.subTest(manifest=key):
                (group,) = update["groups"].values()
                self.assertEqual(group["patterns"], ["*"])
                self.assertNotIn("exclude-patterns", group)

    def test_labels_are_declared_in_the_label_catalogue(self):
        for update in self.updates:
            key = (update["package-ecosystem"], update["directory"])
            with self.subTest(manifest=key):
                self.assertIn("type:chore", update["labels"])
                self.assertLessEqual(set(update["labels"]), self.labels)

    def test_vcpkg_ignores_release_tags_not_newer_than_the_baseline(self):
        vcpkg = self.updates_by_key[("vcpkg", "/")]
        actions = self.updates_by_key[("github-actions", "/")]
        (ignore,) = vcpkg["ignore"]
        self.assertEqual(ignore["dependency-name"], "github.com/microsoft/vcpkg")
        (bound,) = ignore["versions"]
        self.assertRegex(bound, r"\A<= \d{4}\.\d{2}\.\d{2}\Z")
        self.assertNotIn("ignore", actions)


if __name__ == "__main__":
    unittest.main()
