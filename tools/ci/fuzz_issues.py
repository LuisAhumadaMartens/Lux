import argparse
import json
import pathlib
import subprocess
import sys

LABEL = "fuzz-crash"
LABEL_DESCRIPTION = "A continuous fuzzing run found a crash, leak, timeout or out-of-memory"


def issue_title(finding):
    return f"Fuzz finding: {finding['kind']} in {finding['target']}"


def issue_body(finding, run_url):
    lines = [
        f"Continuous fuzzing found a {finding['kind']} in "
        f"`{finding['target']}`.",
        "",
        f"Run: {run_url}",
        "",
        "Reproducer checksums (SHA-256):",
        "",
    ]
    lines += [f"- `{item['sha256']}` ({item['file'].split('-')[0]})"
              for item in finding["reproducers"]]
    lines += [
        "",
        "The reproducer and the sanitizer report are not attached here. "
        "A suspected vulnerability follows SECURITY.md before any public "
        "detail. Maintainers can rediscover the input by dispatching the "
        "Continuous fuzzing workflow with this target and a longer budget. "
        "Once fixed, add the minimised input to "
        f"`test/fuzz/{finding['target']}/regressions/`.",
    ]
    return "\n".join(lines) + "\n"


def gh(arguments, check=True):
    return subprocess.run(["gh"] + arguments, check=check,
                          capture_output=True, text=True)


def open_issues(repository, runner=gh):
    output = runner(["issue", "list", "--repo", repository, "--state", "open",
                     "--label", LABEL, "--limit", "200", "--json",
                     "number,title,body"]).stdout
    return {item["title"]: item for item in json.loads(output)}


def file_issues(findings, repository, run_url, runner=gh):
    runner(["label", "create", LABEL, "--repo", repository, "--color",
            "B60205", "--description", LABEL_DESCRIPTION, "--force"],
           check=False)
    existing = open_issues(repository, runner)
    created = []
    for finding in findings:
        title = issue_title(finding)
        if title in existing:
            issue = existing[title]
            unseen = [item for item in finding["reproducers"]
                      if item["sha256"] not in (issue.get("body") or "")]
            if unseen:
                runner(["issue", "comment", str(issue["number"]), "--repo",
                        repository, "--body",
                        issue_body({**finding, "reproducers": unseen},
                                   run_url)])
            continue
        runner(["issue", "create", "--repo", repository, "--title", title,
                "--label", LABEL, "--body", issue_body(finding, run_url)])
        created.append(title)
    return created


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Open one issue per fuzz finding without its reproducer.")
    parser.add_argument("--findings", required=True, type=pathlib.Path)
    parser.add_argument("--repository", required=True)
    parser.add_argument("--run-url", required=True)
    arguments = parser.parse_args(argv)
    findings = json.loads(arguments.findings.read_text(encoding="utf-8"))
    created = file_issues(findings, arguments.repository, arguments.run_url)
    print(f"{len(findings)} findings, {len(created)} issues opened")
    return 0


if __name__ == "__main__":
    sys.exit(main())
