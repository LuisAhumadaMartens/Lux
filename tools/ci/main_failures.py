import json
import os
import re
import sys
import urllib.request


def job_names(text):
    names = {}
    current = None
    in_jobs = False
    for line in text.splitlines():
        if line == "jobs:":
            in_jobs = True
            continue
        if not in_jobs:
            continue
        job = re.fullmatch(r"  ([A-Za-z0-9_-]+):", line)
        if job:
            current = job.group(1)
            names[current] = current
            continue
        name = re.fullmatch(r"    name: (.+)", line)
        if current and name:
            names[current] = name.group(1).strip().strip('"')
    return names


def name_pattern(name):
    pattern = re.escape(name)
    for expression, value in (
            ("${{ needs.changes.outputs.llvm_major }}", r"[0-9]+"),
            ("${{ matrix.shard }}", r"[0-9]+"),
            ("${{ matrix.name }}", r"[^)]+")):
        pattern = pattern.replace(re.escape(expression), value)
    return re.compile(pattern + r"(?: / .+)?")


def job_patterns(text):
    jobs = {}
    for job_id, name in job_names(text).items():
        if name == "${{ matrix.name }}":
            section = text.partition(f"\n  {job_id}:\n")[2]
            section = re.split(r"\n  [A-Za-z0-9_-]+:", section, maxsplit=1)[0]
            names = re.findall(r"(?m)^          - name: (.+)$", section)
        else:
            names = (name,)
        jobs[job_id] = tuple(map(name_pattern, names))
    return jobs


def failure_signature(job):
    return job["name"], tuple(step["name"] for step in job.get("steps", ())
                              if step["conclusion"] == "failure")


def shared_failures(patterns, main_jobs, pr_jobs):
    main_failures = {failure_signature(job) for job in main_jobs
                     if job["conclusion"] == "failure"}
    shared = []
    for job_id, names in patterns.items():
        jobs = [job for job in pr_jobs if any(name.fullmatch(job["name"]) for name in names)]
        failed = [failure_signature(job) for job in jobs if job["conclusion"] == "failure"]
        if not failed or any(job["conclusion"] not in ("success", "skipped", "failure")
                             for job in jobs):
            continue
        if all(steps for _, steps in failed) and main_failures.issuperset(failed):
            shared.append(job_id)
    return sorted(shared)


def api(url, token):
    request = urllib.request.Request(url, headers={
        "Authorization": f"Bearer {token}",
        "Accept": "application/vnd.github+json",
    })
    with urllib.request.urlopen(request, timeout=30) as response:
        return json.load(response)


def run_jobs(base, run_id, token):
    result = api(f"{base}/runs/{run_id}/jobs?filter=latest&per_page=100", token)
    jobs = result["jobs"]
    if len(jobs) != result["total_count"]:
        return []
    return jobs


def latest_main_jobs(base, token):
    runs = api(f"{base}/workflows/ci.yml/runs?branch=main&event=push&status=completed&per_page=20",
               token)["workflow_runs"]
    for run in runs:
        if run["conclusion"] not in ("success", "failure"):
            continue
        return run["id"], run_jobs(base, run["id"], token)
    return None, []


def main():
    with open(".github/workflows/ci.yml", encoding="utf-8") as handle:
        workflow = handle.read()
    patterns = job_patterns(workflow)
    patterns.pop("ci-ok", None)
    known = []
    try:
        repo = os.environ["GITHUB_REPOSITORY"]
        token = os.environ["GITHUB_TOKEN"]
        base = f"https://api.github.com/repos/{repo}/actions"
        run_id, main_jobs = latest_main_jobs(base, token)
        if any(job["conclusion"] == "failure" for job in main_jobs):
            pr_jobs = run_jobs(base, os.environ["GITHUB_RUN_ID"], token)
            known = shared_failures(patterns, main_jobs, pr_jobs)
    except (OSError, ValueError, KeyError) as error:
        print(f"Could not compare CI results with main: {error}", file=sys.stderr)
        run_id = None
    print(json.dumps({"run": run_id, "jobs": known}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
