import argparse
import json
import pathlib
import re
import subprocess
import sys
import tempfile

TITLE = "Promote staging to main"
KEYWORDS = r"(?:close[sd]?|fix(?:e[sd])?|resolve[sd]?)"


def closing_pattern(repository):
    owner, _, name = repository.partition("/")
    repo = rf"{re.escape(owner)}/{re.escape(name)}"
    reference = (rf"(?:{repo}#|https://github\.com/{repo}/issues/|#)"
                 r"(\d+)")
    return re.compile(rf"(?<![\w/#]){KEYWORDS}:?[ \t]+{reference}(?![\w/])",
                      re.IGNORECASE)


def closed_issues(body, repository):
    text = re.sub(r"```.*?```|`[^`\n]*`|<!--.*?-->", "", body or "",
                  flags=re.DOTALL)
    return [int(number) for number in closing_pattern(repository).findall(text)]


def promotion_body(pulls, repository, head="staging"):
    pulls = sorted(pulls, key=lambda pull: pull["number"])
    own = {pull["number"] for pull in pulls}
    issues = sorted({issue for pull in pulls
                     for issue in closed_issues(pull.get("body"), repository)
                     if issue not in own})
    lines = [f"Promotes `{head}` to `main`. The full matrix runs on this pull request.",
             "Fix any failure on `staging` and cut a new promotion snapshot.", ""]
    if pulls:
        lines.append(f"## Pull requests ({len(pulls)})")
        lines.append("")
        lines.extend(f"- #{pull['number']} {pull['title'].strip()}" for pull in pulls)
    else:
        lines.append("No pull requests have merged into `staging` since the last promotion.")
    if issues:
        lines.extend(["", "## Issues", ""])
        lines.extend(f"Closes #{issue}" for issue in issues)
    return "\n".join(lines) + "\n"


def promoted_pulls(pulls, commits):
    commits = set(commits)
    return [pull for pull in pulls
            if (pull.get("mergeCommit") or {}).get("oid") in commits]


def run(command):
    return subprocess.run(command, capture_output=True, text=True, check=True).stdout


def pending_commits(remote, base, head):
    branches = list(dict.fromkeys([base, head, "staging"]))
    run(["git", "fetch", "--quiet", remote, *branches])
    if head.startswith("promote/"):
        try:
            run(["git", "merge-base", "--is-ancestor", f"{remote}/{head}",
                 f"{remote}/staging"])
        except subprocess.CalledProcessError as error:
            if error.returncode != 1:
                raise
            raise ValueError(f"{head} is not a snapshot of staging.") from error
    return run(["git", "rev-list", f"{remote}/{base}..{remote}/{head}"]).split()


def merged_pulls(repository, limit):
    return json.loads(run([
        "gh", "pr", "list", "--repo", repository, "--base", "staging", "--state", "merged",
        "--limit", str(limit), "--json", "number,title,body,mergeCommit"]))


def open_promotion(repository, base, head):
    found = json.loads(run([
        "gh", "pr", "list", "--repo", repository, "--base", base, "--head", head,
        "--state", "open", "--json", "number"]))
    return found[0]["number"] if found else None


def publish(repository, base, head, body):
    with tempfile.TemporaryDirectory() as directory:
        path = pathlib.Path(directory) / "body.md"
        path.write_text(body, encoding="utf-8")
        number = open_promotion(repository, base, head)
        if number:
            run(["gh", "pr", "edit", str(number), "--repo", repository,
                 "--body-file", str(path)])
            return f"Updated #{number}"
        return run(["gh", "pr", "create", "--repo", repository, "--base", base,
                    "--head", head, "--title", TITLE, "--body-file", str(path)]).strip()


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Build the staging to main promotion pull request")
    parser.add_argument("--repo", required=True, help="owner/name")
    parser.add_argument("--remote", default="origin")
    parser.add_argument("--base", default="main")
    parser.add_argument("--head", default="staging",
                        help="promotion snapshot (promote/<name>) or staging for a preview")
    parser.add_argument("--limit", type=int, default=1000)
    parser.add_argument("--publish", action="store_true",
                        help="open the promotion pull request, or update its body")
    args = parser.parse_args(argv)
    if args.publish and (args.base != "main" or not re.fullmatch(r"promote/.+", args.head)):
        parser.error("--publish requires --base main and --head promote/<name>")
    try:
        commits = pending_commits(args.remote, args.base, args.head)
    except ValueError as error:
        parser.error(str(error))
    if args.publish and not commits:
        print(f"{args.head} has nothing to promote.", file=sys.stderr)
        return 1
    pulls = promoted_pulls(merged_pulls(args.repo, args.limit), commits)
    body = promotion_body(pulls, args.repo, args.head)
    if args.publish:
        print(publish(args.repo, args.base, args.head, body))
    else:
        sys.stdout.write(body)
    return 0


if __name__ == "__main__":
    sys.exit(main())
