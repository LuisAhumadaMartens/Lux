import http.client
import json
import os
import re
import sys
import urllib.request

AGGREGATE_JOB = "ci-ok"
BASELINE_BRANCH = "main"
BASELINE_EVENT = "push"
SETTLED = ("success", "failure")
PAGE_SIZE = 100
WORKFLOW = ".github/workflows/ci.yml"


class EvidenceError(ValueError):
    pass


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


def unexpanded_names(text):
    names = set()
    for name in job_names(text).values():
        if "${{" not in name:
            continue
        names.add(name)
        expression = re.fullmatch(r"\$\{\{\s*(.+?)\s*\}\}", name)
        if expression:
            names.add(expression.group(1))
    return frozenset(names)


def job_members(text, jobs):
    patterns = job_patterns(text)
    unexpanded = unexpanded_names(text)
    members = {job_id: [] for job_id in patterns}
    unplaced = []
    for job in jobs:
        owners = [job_id for job_id, names in patterns.items()
                  if any(name.fullmatch(job["name"]) for name in names)]
        if len(owners) == 1:
            members[owners[0]].append(job)
        elif owners or job["conclusion"] != "skipped" or job["name"] not in unexpanded:
            unplaced.append(job["name"])
    return members, sorted(unplaced)


def failure_signature(job):
    return job["name"], tuple(step["name"] for step in job["steps"]
                              if step["conclusion"] == "failure")


def shared_failures(text, main_jobs, pr_jobs):
    members, unplaced = job_members(text, pr_jobs)
    if unplaced:
        raise EvidenceError("No job in the workflow accounts for " + ", ".join(unplaced))
    main_failures = {failure_signature(job) for job in main_jobs
                     if job["conclusion"] == "failure"}
    shared = []
    for job_id, jobs in members.items():
        failed = [failure_signature(job) for job in jobs if job["conclusion"] == "failure"]
        if job_id == AGGREGATE_JOB or not failed:
            continue
        if any(job["conclusion"] not in ("success", "skipped", "failure") for job in jobs):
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


def field(record, name, kind):
    value = record.get(name) if isinstance(record, dict) else None
    if type(value) is not kind:
        raise EvidenceError(f"The response has no usable {name}")
    return value


def job_record(job, run_id, attempt):
    if field(job, "run_id", int) != run_id or field(job, "run_attempt", int) != attempt:
        raise EvidenceError(f"A listed job is not part of attempt {attempt} of run {run_id}")
    steps = job.get("steps")
    return {
        "id": field(job, "id", int),
        "name": field(job, "name", str),
        "status": field(job, "status", str),
        "conclusion": job.get("conclusion"),
        "steps": [{"name": field(step, "name", str), "conclusion": step.get("conclusion")}
                  for step in ([] if steps is None else field(job, "steps", list))],
    }


def attempt_jobs(fetch, base, run_id, attempt):
    jobs = {}
    total = None
    page = 1
    while total is None or page <= -(-total // PAGE_SIZE):
        result = fetch(f"{base}/runs/{run_id}/attempts/{attempt}/jobs"
                       f"?per_page={PAGE_SIZE}&page={page}")
        count = field(result, "total_count", int)
        if total not in (None, count):
            raise EvidenceError(f"The job list of run {run_id} changed while it was read")
        total = count
        for job in field(result, "jobs", list):
            record = job_record(job, run_id, attempt)
            jobs[record["id"]] = record
        page += 1
    if len(jobs) != total:
        raise EvidenceError(f"The job list of attempt {attempt} of run {run_id} is incomplete")
    return list(jobs.values())


def baseline_attempt(fetch, base):
    runs = fetch(f"{base}/workflows/ci.yml/runs?branch={BASELINE_BRANCH}"
                 f"&event={BASELINE_EVENT}&status=completed&per_page=20")
    for run in field(runs, "workflow_runs", list):
        if (field(run, "head_branch", str) != BASELINE_BRANCH
                or field(run, "event", str) != BASELINE_EVENT):
            raise EvidenceError("The run list holds a run that is not a push to main")
        if field(run, "status", str) == "completed" and run.get("conclusion") in SETTLED:
            return field(run, "id", int), field(run, "run_attempt", int)
    return None


def comparison(text, base, run_id, attempt, fetch):
    baseline = baseline_attempt(fetch, base)
    if baseline is None:
        return {"run": None, "attempt": None, "jobs": []}
    main_jobs = attempt_jobs(fetch, base, *baseline)
    if any(job["status"] != "completed" for job in main_jobs):
        raise EvidenceError("The selected attempt on main still has unfinished jobs")
    known = []
    if any(job["conclusion"] == "failure" for job in main_jobs):
        known = shared_failures(text, main_jobs, attempt_jobs(fetch, base, run_id, attempt))
    return {"run": baseline[0], "attempt": baseline[1], "jobs": known}


def report(environ, fetch=api, workflow=WORKFLOW):
    try:
        with open(workflow, encoding="utf-8") as handle:
            text = handle.read()
        token = environ["GITHUB_TOKEN"]
        base = f"https://api.github.com/repos/{environ['GITHUB_REPOSITORY']}/actions"
        return comparison(text, base, int(environ["GITHUB_RUN_ID"]),
                          int(environ["GITHUB_RUN_ATTEMPT"]),
                          lambda url: fetch(url, token)), ""
    except (OSError, http.client.HTTPException, ValueError, KeyError) as error:
        return ({"run": None, "attempt": None, "jobs": []},
                f"Could not compare CI results with main, so no failure is waived: {error!r}")


def main():
    result, diagnostic = report(os.environ)
    if diagnostic:
        print(diagnostic, file=sys.stderr)
    elif result["run"] is None:
        print("No push run on main has concluded with success or failure; no failure is waived.",
              file=sys.stderr)
    else:
        print(f"Compared with attempt {result['attempt']} of run {result['run']} on main.",
              file=sys.stderr)
    print(json.dumps(result))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
