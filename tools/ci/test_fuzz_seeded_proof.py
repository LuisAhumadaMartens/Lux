import json
import pathlib
import subprocess
import tempfile
import unittest
from unittest import mock

import fuzz_seeded_proof

INVENTORY = {
    "modules": [
        {"name": "Scenario", "sources": ["app/scenario.cc"],
         "targets": ["scenario_fuzzer"]},
        {"name": "Other", "sources": ["lib/other.cc"],
         "targets": ["other_fuzzer"]},
    ]
}
TARGETS = {"scenario_fuzzer": {}, "other_fuzzer": {}}
PATCH = """diff --git a/app/scenario.cc b/app/scenario.cc
--- a/app/scenario.cc
+++ b/app/scenario.cc
@@ -1,2 +1,2 @@
 int Parse() {
-  return 0;
+  return 1;
"""
RUN = subprocess.run
PROOF = {"patch": "bug.patch", "target": "scenario_fuzzer",
         "finding": "crash", "paths": ["app/scenario.cc"]}


class LoadProofsTest(unittest.TestCase):
    def test_a_proof_needs_a_patch_target_and_finding(self):
        with tempfile.TemporaryDirectory() as directory:
            manifest = pathlib.Path(directory) / "proofs.json"
            manifest.write_text(json.dumps([
                {"patch": "a.patch", "target": "a_fuzzer",
                 "finding": "crash"},
                {"patch": "b.patch", "target": ""},
            ]))
            proofs, problems = fuzz_seeded_proof.load_proofs(manifest)
        self.assertEqual(len(proofs), 2)
        self.assertEqual(problems, ["proof 1 has no target",
                                    "proof 1 has no finding"])

    def test_the_checked_in_proofs_are_complete(self):
        root = pathlib.Path(__file__).resolve().parents[2]
        manifest = root / "test/fuzz/seeded/proofs.json"
        proofs, problems = fuzz_seeded_proof.load_proofs(manifest)
        self.assertEqual(problems, [])
        self.assertTrue(proofs)
        inventory = json.loads((root / "tools/ci/fuzz_inventory.json")
                               .read_text(encoding="utf-8"))
        targets = {target for module in inventory["modules"]
                   for target in module["targets"]}
        for proof in proofs:
            patch = manifest.parent / proof["patch"]
            paths = fuzz_seeded_proof.patched_paths(
                patch.read_text(encoding="utf-8"))
            self.assertTrue(paths)
            self.assertIn(proof["target"], targets)
            subprocess.run(["git", "apply", "--check", str(patch)],
                           cwd=root, check=True)


class PatchedPathsTest(unittest.TestCase):
    def test_paths_come_from_the_new_file_names(self):
        self.assertEqual(fuzz_seeded_proof.patched_paths(PATCH),
                         ["app/scenario.cc"])


class ProofProblemsTest(unittest.TestCase):
    def test_a_proof_passes_when_its_target_finds_the_bug(self):
        findings = [{"target": "scenario_fuzzer", "kind": "crash"}]
        self.assertEqual(fuzz_seeded_proof.proof_problems(
            PROOF, ["scenario_fuzzer"], findings), [])

    def test_a_proof_fails_when_the_target_is_not_selected(self):
        problems = fuzz_seeded_proof.proof_problems(PROOF, ["other_fuzzer"],
                                                    [])
        self.assertIn("did not select scenario_fuzzer", problems[0])

    def test_a_proof_fails_when_nothing_is_found(self):
        problems = fuzz_seeded_proof.proof_problems(
            PROOF, ["scenario_fuzzer"], [])
        self.assertIn("found nothing, expected crash", problems[0])

    def test_a_proof_fails_on_another_kind_of_finding(self):
        findings = [{"target": "scenario_fuzzer", "kind": "timeout"},
                    {"target": "other_fuzzer", "kind": "crash"}]
        problems = fuzz_seeded_proof.proof_problems(
            PROOF, ["scenario_fuzzer"], findings)
        self.assertIn("found timeout, expected crash", problems[0])


class RunProofTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.directory.name) / "repo"
        source = self.root / "app/scenario.cc"
        source.parent.mkdir(parents=True)
        source.write_text("int Parse() {\n  return 0;\n")
        subprocess.run(["git", "init", "-q", str(self.root)], check=True)
        self.manifest = self.root / "seeded/proofs.json"
        self.manifest.parent.mkdir()
        (self.manifest.parent / "bug.patch").write_text(PATCH)
        self.source = source

    def tearDown(self):
        self.directory.cleanup()

    def run_proof(self, fuzz):
        arguments = fuzz_seeded_proof.parse_arguments([
            "--build-dir", "build", "--root", str(self.root),
            "--work-dir", str(self.root.parent / "work"), "--seconds", "5",
            "--manifest", str(self.manifest)])
        builds = []
        patched = []

        def fake_run(command, **keywords):
            if command[0] == "cmake":
                builds.append(command[command.index("--target") + 1:])
                patched.append(self.source.read_text())
                return subprocess.CompletedProcess(command, 0)
            return RUN(command, **keywords)

        with mock.patch.object(fuzz_seeded_proof.subprocess, "run",
                               side_effect=fake_run), \
                mock.patch.object(fuzz_seeded_proof.fuzz_batch, "main",
                                  side_effect=fuzz):
            problems = fuzz_seeded_proof.run_proof(
                arguments, INVENTORY, TARGETS,
                {"patch": "bug.patch", "target": "scenario_fuzzer",
                 "finding": "crash"}, 0)
        return problems, builds, patched

    def test_the_patch_is_fuzzed_and_then_reverted(self):
        seen = {}

        def fuzz(argv):
            seen["changed"] = pathlib.Path(
                argv[argv.index("--changed-files") + 1]).read_text()
            seen["source"] = self.source.read_text()
            report = pathlib.Path(argv[argv.index("--report-dir") + 1])
            report.mkdir(parents=True)
            (report / "findings.json").write_text(json.dumps(
                [{"target": "scenario_fuzzer", "kind": "crash"}]))
            return 1

        problems, builds, patched = self.run_proof(fuzz)
        self.assertEqual(problems, [])
        self.assertEqual(seen["changed"], "app/scenario.cc\n")
        self.assertIn("return 1;", seen["source"])
        self.assertEqual(builds, [["scenario_fuzzer"], ["scenario_fuzzer"]])
        self.assertIn("return 1;", patched[0])
        self.assertIn("return 0;", patched[1])
        self.assertIn("return 0;", self.source.read_text())

    def test_the_patch_is_reverted_when_fuzzing_fails(self):
        def fuzz(argv):
            raise RuntimeError("fuzzing broke")

        with self.assertRaises(RuntimeError):
            self.run_proof(fuzz)
        self.assertIn("return 0;", self.source.read_text())

    def test_a_missed_bug_is_a_problem(self):
        def fuzz(argv):
            report = pathlib.Path(argv[argv.index("--report-dir") + 1])
            report.mkdir(parents=True)
            (report / "findings.json").write_text("[]\n")
            return 0

        problems, _, _ = self.run_proof(fuzz)
        self.assertEqual(len(problems), 1)
        self.assertIn("found nothing", problems[0])


if __name__ == "__main__":
    unittest.main()
