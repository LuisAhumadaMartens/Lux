import http.client
import json
import os
import re
import sys
import urllib.request
from collections import Counter

AGGREGATE_JOB = "ci-ok"
BASELINE_BRANCH = "main"
BASELINE_EVENT = "push"
CONCLUSIONS = ("action_required", "cancelled", "failure", "neutral", "skipped", "stale",
               "startup_failure", "success", "timed_out")
SETTLED = ("success", "failure")
PAGE_SIZE = 100
WORKFLOW = ".github/workflows/ci.yml"
IGNORED_LABEL_NAME_PREFIX = (
    "${{ github.event.action == 'labeled' && github.event.label.name != 'full-ci' "
    "&& 'Ignored label / ' || '' }}"
)
SKIPPED_LABEL_NAME_PREFIX = (
    "${{ (((github.event.action == 'labeled') && (github.event.label.name != 'full-ci') "
    "&& 'Ignored label / ') || '') }}"
)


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
            names[current] = name.group(1).strip().strip('"').removeprefix(IGNORED_LABEL_NAME_PREFIX)
    return names


def name_pattern(name, reusable):
    pattern = re.escape(name)
    for expression, value in (
            ("${{ needs.changes.outputs.llvm_major }}", r"[0-9]+"),
            ("${{ matrix.shard }}", r"[0-9]+"),
            ("${{ matrix.name }}", r"[^)]+")):
        pattern = pattern.replace(re.escape(expression), value)
    suffix = r"(?: / .+)?" if reusable else ""
    return re.compile(pattern + suffix)


def job_patterns(text, names):
    jobs = {}
    for job_id, name in names.items():
        section = text.partition(f"\n  {job_id}:\n")[2]
        section = re.split(r"\n  [A-Za-z0-9_-]+:", section, maxsplit=1)[0]
        reusable = re.search(r"(?m)^    uses: ", section) is not None
        variants = (re.findall(r"(?m)^          - name: (.+)$", section)
                    if name == "${{ matrix.name }}" else (name,))
        jobs[job_id] = tuple(name_pattern(variant, reusable) for variant in variants)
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
    patterns = job_patterns(text, job_names(text))
    unexpanded = unexpanded_names(text)
    members = {job_id: [] for job_id in patterns}
    unplaced = []
    for job in jobs:
        name = job["name"]
        if job["conclusion"] == "skipped":
            name = name.removeprefix(SKIPPED_LABEL_NAME_PREFIX).removeprefix(IGNORED_LABEL_NAME_PREFIX)
        owners = [job_id for job_id, names in patterns.items()
                  if any(pattern.fullmatch(name) for pattern in names)]
        if len(owners) == 1:
            members[owners[0]].append(job)
        elif owners or job["conclusion"] != "skipped" or name not in unexpanded:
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


def conclusion(record, unfinished=False):
    if unfinished and "conclusion" in record and record["conclusion"] is None:
        return None
    value = field(record, "conclusion", str)
    if value not in CONCLUSIONS:
        raise EvidenceError(f"The response has an unrecognised conclusion {value!r}")
    return value


def job_record(job, run_id, attempt):
    if field(job, "run_id", int) != run_id or field(job, "run_attempt", int) != attempt:
        raise EvidenceError(f"A listed job is not part of attempt {attempt} of run {run_id}")
    status = field(job, "status", str)
    return {
        "id": field(job, "id", int),
        "name": field(job, "name", str),
        "status": status,
        "conclusion": (conclusion(job) if status == "completed"
                       else field(job, "conclusion", type(None))),
        "steps": [{"name": field(step, "name", str),
                   "conclusion": conclusion(step, unfinished=status != "completed")}
                  for step in field(job, "steps", list)],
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
        page_jobs = field(result, "jobs", list)
        remaining = total - (page - 1) * PAGE_SIZE
        if len(page_jobs) != min(PAGE_SIZE, remaining):
            raise EvidenceError(f"The job list of attempt {attempt} of run {run_id} is incomplete")
        for job in page_jobs:
            record = job_record(job, run_id, attempt)
            if record["id"] in jobs:
                raise EvidenceError(f"The job list of run {run_id} repeats job {record['id']}")
            jobs[record["id"]] = record
        page += 1
    return list(jobs.values())


def baseline_attempt(fetch, base):
    runs = fetch(f"{base}/workflows/ci.yml/runs?branch={BASELINE_BRANCH}"
                 f"&event={BASELINE_EVENT}&status=completed&per_page=20")
    for run in field(runs, "workflow_runs", list):
        if (field(run, "head_branch", str) != BASELINE_BRANCH
                or field(run, "event", str) != BASELINE_EVENT):
            raise EvidenceError("The run list holds a run that is not a push to main")
        if field(run, "status", str) == "completed" and conclusion(run) in SETTLED:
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
        pr_jobs = attempt_jobs(fetch, base, run_id, attempt)
        known = shared_failures(text, main_jobs, pr_jobs)
        if known and attempt > 1:
            first_jobs = attempt_jobs(fetch, base, run_id, 1)
            if Counter(job["name"] for job in first_jobs) != Counter(job["name"] for job in pr_jobs):
                raise EvidenceError("The pull request rerun did not list the original set of jobs")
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
