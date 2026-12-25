import argparse
import json
import os
import subprocess
import sys

ACTIVE_STATUSES = ("queued", "in_progress", "waiting", "pending", "requested")
RUN_LIMIT = "100"


def gh(arguments, check=True):
    return subprocess.run(["gh"] + arguments, check=check, capture_output=True, text=True)


def active_runs(runner, repository, filters):
    runs = {}
    for status in ACTIVE_STATUSES:
        arguments = ["run", "list", "--repo", repository, "--status", status,
                     "--limit", RUN_LIMIT, "--json", "databaseId,headSha,event,workflowName,createdAt"]
        for name, value in filters:
            arguments += ["--" + name, value]
        output = runner(arguments).stdout
        for run in json.loads(output or "[]"):
            runs[run["databaseId"]] = run
    return [runs[key] for key in sorted(runs)]


def cancel(runner, repository, run_id):
    runner(["run", "cancel", "--repo", repository, str(run_id)], check=False)


def cancel_pull_request_runs(runner, repository, head_ref, head_sha, own_run_id, closed_at=None):
    cancelled = []
    for run in active_runs(runner, repository, [("branch", head_ref), ("event", "pull_request")]):
        if run["headSha"] != head_sha or run["databaseId"] == own_run_id:
            continue
        if closed_at and run["createdAt"] > closed_at:
            continue
        cancel(runner, repository, run["databaseId"])
        cancelled.append(run["databaseId"])
    return cancelled


def workflow_file(workflow_ref):
    path = workflow_ref.split("@", 1)[0]
    return path.rsplit("/", 1)[-1]


def skip_duplicate_schedule(runner, repository, workflow_ref, head_sha, own_run_id):
    filters = [("workflow", workflow_file(workflow_ref)), ("event", "push"), ("commit", head_sha)]
    duplicates = [run for run in active_runs(runner, repository, filters)
                  if run["databaseId"] != own_run_id and run["headSha"] == head_sha]
    if not duplicates:
        return None
    cancel(runner, repository, own_run_id)
    return duplicates[0]["databaseId"]


def main(argv=None, runner=gh, environ=None):
    environ = os.environ if environ is None else environ
    parser = argparse.ArgumentParser(
        description="Cancel workflow runs that no longer matter.")
    commands = parser.add_subparsers(dest="command", required=True)
    pull_request = commands.add_parser(
        "pull-request", help="Cancel the active runs of a closed pull request.")
    pull_request.add_argument("--head-ref", default=environ.get("HEAD_REF"))
    pull_request.add_argument("--head-sha", default=environ.get("HEAD_SHA"))
    pull_request.add_argument("--closed-at", default=environ.get("CLOSED_AT"))
    commands.add_parser(
        "duplicate-schedule",
        help="Cancel this scheduled run when a push run covers the same commit.")
    arguments = parser.parse_args(argv)
    repository = environ.get("GITHUB_REPOSITORY")
    own_run_id = int(environ.get("GITHUB_RUN_ID", "0"))
    if not repository:
        parser.error("GITHUB_REPOSITORY is required")
    if arguments.command == "pull-request":
        if not arguments.head_ref or not arguments.head_sha:
            parser.error("--head-ref and --head-sha (or HEAD_REF and HEAD_SHA) are required")
        cancelled = cancel_pull_request_runs(
            runner, repository, arguments.head_ref, arguments.head_sha, own_run_id,
            arguments.closed_at)
        print(f"cancelled {len(cancelled)} active runs of the pull request")
        return 0
    workflow_ref = environ.get("GITHUB_WORKFLOW_REF")
    head_sha = environ.get("GITHUB_SHA")
    if not workflow_ref or not head_sha:
        parser.error("GITHUB_WORKFLOW_REF and GITHUB_SHA are required")
    duplicate = skip_duplicate_schedule(runner, repository, workflow_ref, head_sha, own_run_id)
    if duplicate is None:
        print("no push run covers this commit; the scheduled run continues")
    else:
        print(f"push run {duplicate} already covers this commit; cancelled this scheduled run")
    return 0


if __name__ == "__main__":
    sys.exit(main())
