import argparse
import json
import pathlib
import re
import subprocess
import sys

import fuzz_batch

PATCHED_PATH = re.compile(r"^\+\+\+ b/(\S+)$", re.MULTILINE)


def parse_arguments(argv):
    parser = argparse.ArgumentParser(
        description="Prove that code-change fuzzing finds seeded bugs.")
    parser.add_argument("--build-dir", required=True, type=pathlib.Path)
    parser.add_argument("--root", type=pathlib.Path,
                        default=pathlib.Path(__file__).resolve().parents[2])
    parser.add_argument("--work-dir", required=True, type=pathlib.Path)
    parser.add_argument("--seconds", required=True,
                        type=fuzz_batch.run_fuzz_target.positive)
    parser.add_argument("--manifest", type=pathlib.Path)
    return parser.parse_args(argv)


def load_proofs(manifest):
    proofs = json.loads(manifest.read_text(encoding="utf-8"))
    problems = []
    for index, proof in enumerate(proofs):
        for key in ("patch", "target", "finding"):
            if not isinstance(proof.get(key), str) or not proof[key]:
                problems.append(f"proof {index} has no {key}")
    return proofs, problems


def patched_paths(patch_text):
    return sorted(set(PATCHED_PATH.findall(patch_text)))


def proof_problems(proof, selected, findings):
    target = proof["target"]
    if target not in selected:
        return [f"{proof['patch']}: code-change fuzzing did not select "
                f"{target} for {', '.join(proof['paths'])}"]
    kinds = [finding["kind"] for finding in findings
             if finding["target"] == target]
    if proof["finding"] not in kinds:
        found = ", ".join(kinds) or "nothing"
        return [f"{proof['patch']}: {target} found {found}, expected "
                f"{proof['finding']}"]
    return []


def git_apply(root, patch, *options):
    subprocess.run(["git", "apply", *options, str(patch)], cwd=root,
                   check=True)


def run_proof(arguments, inventory, targets, proof, index):
    patch = arguments.manifest.parent / proof["patch"]
    proof["paths"] = patched_paths(patch.read_text(encoding="utf-8"))
    selected = fuzz_batch.select_targets(inventory, targets, proof["paths"])
    work = arguments.work_dir / str(index)
    changed = work / "changed.txt"
    work.mkdir(parents=True, exist_ok=True)
    changed.write_text("\n".join(proof["paths"]) + "\n", encoding="utf-8")
    git_apply(arguments.root, patch, "--check")
    git_apply(arguments.root, patch)
    try:
        if selected:
            subprocess.run(["cmake", "--build", str(arguments.build_dir),
                            "--target", *selected], check=True)
        fuzz_batch.main([
            "--build-dir", str(arguments.build_dir),
            "--root", str(arguments.root),
            "--store", str(work / "store"),
            "--report-dir", str(work / "report"),
            "--seconds", str(arguments.seconds),
            "--changed-files", str(changed),
        ])
    finally:
        git_apply(arguments.root, patch, "--reverse")
        if selected:
            subprocess.run(["cmake", "--build", str(arguments.build_dir),
                            "--target", *selected], check=True)
    findings = json.loads((work / "report" / "findings.json")
                          .read_text(encoding="utf-8"))
    return proof_problems(proof, selected, findings)


def main(argv=None):
    arguments = parse_arguments(argv)
    if arguments.manifest is None:
        arguments.manifest = arguments.root / "test/fuzz/seeded/proofs.json"
    proofs, problems = load_proofs(arguments.manifest)
    if not problems:
        inventory = json.loads(
            (arguments.root / "tools/ci/fuzz_inventory.json")
            .read_text(encoding="utf-8"))
        targets = fuzz_batch.discover_targets(arguments.build_dir)
        for index, proof in enumerate(proofs):
            found = run_proof(arguments, inventory, targets, proof, index)
            problems += found
            if not found:
                print(f"{proof['patch']}: {proof['target']} found the seeded "
                      f"{proof['finding']}")
    for problem in problems:
        print(problem, file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
