import json
import os
import sys
import re
import urllib.request

ALIASES = {"gcc-pull-request": ("Linux x64 GCC 15",)}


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


def job_prefixes(names):
    prefixes = {}
    for job_id, name in names.items():
        name = name.split("${{")[0].strip()
        if name.endswith("("):
            name = name[:-1].strip()
        prefixes[job_id] = ((name,) if name else ()) + ALIASES.get(job_id, ())
    return prefixes


def matches(api_name, prefix):
    return (api_name == prefix or api_name.startswith(prefix + " (")
            or api_name.startswith(prefix + " / "))


def failed_job_ids(prefixes, failed_names):
    found = set()
    for job_id, names in prefixes.items():
        if any(matches(api, prefix) for api in failed_names for prefix in names):
            found.add(job_id)
    return sorted(found)


def api(url, token):
    request = urllib.request.Request(url, headers={
        "Authorization": f"Bearer {token}",
        "Accept": "application/vnd.github+json",
    })
    with urllib.request.urlopen(request, timeout=30) as response:
        return json.load(response)


def latest_main_failures(repo, token):
    base = f"https://api.github.com/repos/{repo}/actions/workflows/ci.yml/runs"
    runs = api(f"{base}?branch=main&event=push&status=completed&per_page=20",
               token)["workflow_runs"]
    for run in runs:
        if run["conclusion"] not in ("success", "failure"):
            continue
        jobs = api(f"{run['jobs_url']}?per_page=100", token)["jobs"]
        return run["id"], [job["name"] for job in jobs
                           if job["conclusion"] == "failure"]
    return None, []


def main():
    with open(".github/workflows/ci.yml", encoding="utf-8") as handle:
        names_by_job = job_names(handle.read())
    try:
        run_id, names = latest_main_failures(os.environ["GITHUB_REPOSITORY"],
                                             os.environ["GITHUB_TOKEN"])
    except (OSError, ValueError, KeyError) as error:
        print(f"Could not read main's CI results: {error}", file=sys.stderr)
        run_id, names = None, []
    known = [job for job in failed_job_ids(job_prefixes(names_by_job), names)
             if job != "ci-ok"]
    print(json.dumps({"run": run_id, "jobs": known}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
