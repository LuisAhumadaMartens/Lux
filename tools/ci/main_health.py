import argparse
import datetime
import json
import os
import re
import subprocess
import sys
import urllib.parse

LABEL = "ci-health"
LABEL_DESCRIPTION = "Tracks the state of CI and security alerts on main"
LABEL_COLOUR = "B60205"
TITLE = "Main CI and security health"
START = "<!-- health:start -->"
END = "<!-- health:end -->"
SELF_PATH = ".github/workflows/main-health.yml"
WORKFLOW_PATH_PREFIX = ".github/workflows/"
PASSED_RUNS = frozenset({"success"})
FAILED_RUNS = frozenset({"failure", "timed_out"})
RUNS_PER_WORKFLOW = 30
JOBS_WITH_LOGS = 25
TESTS_SHOWN = 40
STAMP = re.compile(r"\(automated, [^)]*\)")
LOG_TIMESTAMP = re.compile(r"^\d{4}-\d\d-\d\dT[\d:.]+Z ")
CTEST_HEADER = re.compile(r"^\s*The following tests FAILED:\s*$")
CTEST_ENTRY = re.compile(r"^\s*\d+ - (\S+) \(([^)]+)\)(?: .*)?$")
ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")
GTEST_FAILURE = re.compile(r"^\[  FAILED  \] ([A-Za-z_][\w/]*\.[\w/]+)(?: |,|$)")


def gh(arguments, input_text=None, check=True):
    return subprocess.run(["gh"] + arguments, check=check, capture_output=True,
                          text=True, input=input_text)


def api_items(runner, path, expression, paginate=True):
    arguments = ["api"] + (["--paginate"] if paginate else []) + [path, "--jq", expression]
    output = runner(arguments).stdout
    return [json.loads(line) for line in output.splitlines() if line.strip()]


def parse_failed_tests(log):
    ctest = []
    gtest = []
    in_ctest = False
    for raw in log.splitlines():
        line = ANSI.sub("", LOG_TIMESTAMP.sub("", raw)).rstrip("\r")
        if CTEST_HEADER.match(line):
            in_ctest = True
            continue
        if in_ctest:
            entry = CTEST_ENTRY.match(line)
            if entry:
                ctest.append(f"{entry.group(1)} ({entry.group(2)})")
                continue
            in_ctest = False
        failure = GTEST_FAILURE.match(line)
        if failure:
            gtest.append(f"{failure.group(1)} (Failed)")
    return unique(ctest if ctest else gtest)


def unique(items):
    seen = set()
    result = []
    for item in items:
        if item not in seen:
            seen.add(item)
            result.append(item)
    return result


def latest_decided_run(runs):
    for run in runs:
        if run.get("conclusion") in PASSED_RUNS | FAILED_RUNS:
            return run
    return None


def list_workflows(runner, repository):
    workflows = api_items(
        runner, f"repos/{repository}/actions/workflows?per_page=100",
        ".workflows[] | {id, name, path, state} | tojson")
    return sorted(
        (item for item in workflows
         if item["state"] == "active"
         and item["path"].startswith(WORKFLOW_PATH_PREFIX)
         and item["path"] != SELF_PATH),
        key=lambda item: item["name"].lower())


def latest_run(runner, repository, workflow_id, branch):
    parameters = {
        "branch": branch,
        "status": "completed",
        "exclude_pull_requests": "true",
        "per_page": RUNS_PER_WORKFLOW,
        "page": 1,
    }
    while True:
        query = urllib.parse.urlencode(parameters)
        runs = api_items(
            runner, f"repos/{repository}/actions/workflows/{workflow_id}/runs?{query}",
            ".workflow_runs[] | {id, html_url, head_sha, conclusion} | tojson",
            paginate=False)
        decided = latest_decided_run(runs)
        if decided is not None or len(runs) < RUNS_PER_WORKFLOW:
            return decided
        parameters["page"] += 1


def failed_jobs(runner, repository, run_id):
    jobs = api_items(
        runner, f"repos/{repository}/actions/runs/{run_id}/jobs?filter=latest&per_page=100",
        ".jobs[] | {id, name, conclusion} | tojson")
    return [job for job in jobs if job["conclusion"] in FAILED_RUNS]


def job_log(runner, repository, job_id):
    path = f"repos/{repository}/actions/jobs/{job_id}/logs"
    result = runner(["api", "--allow-escape-sequences", path], check=False)
    return result.stdout if result.returncode == 0 else ""


def workflow_failure(runner, repository, workflow, run):
    jobs = failed_jobs(runner, repository, run["id"])
    tests = []
    for job in jobs[:JOBS_WITH_LOGS]:
        tests += parse_failed_tests(job_log(runner, repository, job["id"]))
    return {
        "name": workflow["name"],
        "run": run,
        "jobs": unique(job["name"] for job in jobs),
        "tests": unique(tests),
    }


def count_alerts(runner, repository, kind, parameters):
    query = urllib.parse.urlencode({"state": "open", "per_page": 100, **parameters})
    result = runner(["api", "--paginate", f"repos/{repository}/{kind}/alerts?{query}",
                     "--jq", ".[].number"], check=False)
    if result.returncode != 0:
        return None
    return len([line for line in result.stdout.splitlines() if line.strip()])


def collect(runner, repository, branch):
    passing = []
    failing = []
    for workflow in list_workflows(runner, repository):
        run = latest_run(runner, repository, workflow["id"], branch)
        if run is None:
            continue
        if run["conclusion"] in PASSED_RUNS:
            passing.append(workflow["name"])
        else:
            failing.append(workflow_failure(runner, repository, workflow, run))
    alerts = {
        "Code scanning": count_alerts(runner, repository, "code-scanning",
                                      {"ref": f"refs/heads/{branch}"}),
        "Dependabot": count_alerts(runner, repository, "dependabot", {}),
    }
    return {"passing": passing, "failing": failing, "alerts": alerts}


def is_failing(health):
    return bool(health["failing"]) or any(count for count in health["alerts"].values())


def render_workflow(entry):
    run = entry["run"]
    lines = [f"- **{entry['name']}** failed on `{run['head_sha'][:7]}` "
             f"([run {run['id']}]({run['html_url']}))"]
    lines += [f"  - {name}" for name in entry["jobs"]]
    lines += [f"  - test: {name}" for name in entry["tests"][:TESTS_SHOWN]]
    hidden = len(entry["tests"]) - TESTS_SHOWN
    if hidden > 0:
        lines.append(f"  - and {hidden} more failing tests")
    return lines


def render_alert(kind, count):
    if count is None:
        return f"- **{kind}** alerts could not be read with this token"
    if count == 0:
        return f"- **{kind}**: no open alerts"
    return f"- **{kind}**: {count} open alert{'s' if count != 1 else ''}"


def render_section(health, generated_at):
    stamp = generated_at.strftime("%Y-%m-%d %H:%M UTC")
    lines = [START, f"## Current status (automated, {stamp})", ""]
    for entry in health["failing"]:
        lines += render_workflow(entry)
    lines += [render_alert(kind, count) for kind, count in health["alerts"].items()]
    if health["passing"]:
        lines += ["", "Passing on main: " + ", ".join(health["passing"]) + "."]
    elif not health["failing"]:
        lines += ["", "No workflow has a completed result on main yet."]
    lines.append(END)
    return "\n".join(lines)


def normalise(section):
    return STAMP.sub("(automated)", section)


def replace_section(body, section):
    body = body or ""
    start = body.find(START)
    end = body.find(END, start + 1) if start >= 0 else -1
    if start >= 0 and end >= 0:
        return body[:start] + section + body[end + len(END):]
    separator = "\n\n" if body.strip() else ""
    return body.rstrip() + separator + section + "\n"


def existing_section(body):
    body = body or ""
    start = body.find(START)
    end = body.find(END, start + 1) if start >= 0 else -1
    if start < 0 or end < 0:
        return ""
    return body[start:end + len(END)]


def choose_issue(issues):
    if not issues:
        return None
    return sorted(issues, key=lambda item: (item["state"] != "OPEN", -item["number"]))[0]


def find_issue(runner, repository):
    output = runner(["issue", "list", "--repo", repository, "--state", "all",
                     "--label", LABEL, "--limit", "50", "--json",
                     "number,title,state,body"]).stdout
    return choose_issue(json.loads(output))


def decide(failing, issue):
    if issue is None:
        return "create" if failing else "none"
    if failing and issue["state"] != "OPEN":
        return "reopen"
    if not failing and issue["state"] == "OPEN":
        return "close"
    return "keep"


def closing_comment(section):
    return ("Every workflow on main passes and no code-scanning or Dependabot alert is open, "
            "so this issue is closed. It reopens when main fails again.\n\n" + section)


def reopening_comment(section):
    return "Main is failing again.\n\n" + section


def update_issue(runner, repository, health, generated_at, dry_run=False):
    section = render_section(health, generated_at)
    failing = is_failing(health)
    issue = find_issue(runner, repository)
    action = decide(failing, issue)
    if dry_run:
        return action, section
    if action == "none":
        return action, section
    if action == "create":
        runner(["label", "create", LABEL, "--repo", repository, "--color", LABEL_COLOUR,
                "--description", LABEL_DESCRIPTION, "--force"], check=False)
        runner(["issue", "create", "--repo", repository, "--title", TITLE, "--label", LABEL,
                "--body-file", "-"], input_text=section + "\n")
        return action, section
    number = str(issue["number"])
    changed = normalise(existing_section(issue["body"])) != normalise(section)
    if changed:
        runner(["issue", "edit", number, "--repo", repository, "--body-file", "-"],
               input_text=replace_section(issue["body"], section))
    if action == "reopen":
        runner(["issue", "reopen", number, "--repo", repository, "--comment",
                reopening_comment(section)])
    elif action == "close":
        runner(["issue", "close", number, "--repo", repository, "--reason", "completed",
                "--comment", closing_comment(section)])
    return action, section


def main(argv=None, runner=gh, clock=None):
    parser = argparse.ArgumentParser(
        description="Keep the ci-health issue in step with CI and security alerts on main.")
    parser.add_argument("--repository", default=os.environ.get("GITHUB_REPOSITORY"))
    parser.add_argument("--branch", default="main")
    parser.add_argument("--dry-run", action="store_true")
    arguments = parser.parse_args(argv)
    if not arguments.repository:
        parser.error("--repository or GITHUB_REPOSITORY is required")
    now = clock() if clock else datetime.datetime.now(datetime.timezone.utc)
    health = collect(runner, arguments.repository, arguments.branch)
    action, section = update_issue(runner, arguments.repository, health, now, arguments.dry_run)
    if arguments.dry_run:
        print(section)
    print(f"{len(health['failing'])} failing workflows, "
          f"{len(health['passing'])} passing, issue action: {action}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
