import json
import os
import re
import subprocess
import sys

IDENTITY = re.compile(
    r"\b(claude|anthropic|copilot|codex|openai|chatgpt|gemini|cursoragent|aider)\b",
    re.IGNORECASE)
TRAILER = re.compile(r"^\s*co-authored-by:(?P<value>.*)$", re.IGNORECASE | re.MULTILINE)
FOOTER = (
    re.compile(r"^[\W_]*generated\s+(?:by|with)\b.*\b(?:ai|llm|claude|anthropic|copilot|codex"
               r"|openai|chatgpt|gemini)\b", re.IGNORECASE | re.MULTILINE),
    re.compile("\U0001F916"),
    re.compile(r"claude\.(?:com|ai)/(?:claude-)?code", re.IGNORECASE),
    re.compile(r"\[claude code\]", re.IGNORECASE),
)
SEPARATOR = "\x1e"
FIELD = "\x1f"
LOG_FORMAT = FIELD.join(("%H", "%an", "%ae", "%cn", "%ce", "%B")) + SEPARATOR

COMMIT_HELP = ("Amend the commit author and committer (git commit --amend --reset-author "
               "after setting user.name and user.email) and remove the trailer or footer "
               "from the message, then push the corrected history.")
TEXT_HELP = ("Edit the pull request title or description and remove the attribution footer, "
             "then add any label or push a commit so the check reads the new text.")


def commit_violations(records):
    found = []
    for sha, author_name, author_email, committer_name, committer_email, message in records:
        short = sha[:10]
        identity = (author_name, author_email, committer_name, committer_email)
        if any(IDENTITY.search(value) for value in identity):
            found.append(f"Commit {short} has an assistant identity: author {author_name} "
                         f"<{author_email}>, committer {committer_name} <{committer_email}>")
        for trailer in TRAILER.finditer(message):
            if IDENTITY.search(trailer.group("value")):
                found.append(f"Commit {short} has a Co-Authored-By trailer naming an "
                             f"assistant:{trailer.group('value').rstrip()}")
        for pattern in FOOTER:
            if pattern.search(message):
                found.append(f"Commit {short} has an assistant attribution footer in its "
                             "message")
                break
    return found


def text_violations(title, body):
    found = []
    for label, text in (("title", title), ("description", body)):
        for pattern in FOOTER:
            if pattern.search(text or ""):
                found.append(f"The pull request {label} has an assistant attribution footer")
                break
    return found


def parse_log(output):
    records = []
    for chunk in output.split(SEPARATOR):
        chunk = chunk.lstrip("\n")
        if not chunk:
            continue
        fields = chunk.split(FIELD, 5)
        if len(fields) == 6:
            records.append(tuple(fields))
    return records


def read_commits(base, head):
    result = subprocess.run(
        ["git", "log", f"--format={LOG_FORMAT}", f"{base}..{head}"],
        check=True, capture_output=True, text=True)
    return parse_log(result.stdout)


def main():
    if os.environ.get("GITHUB_EVENT_NAME") != "pull_request":
        print("Not a pull request: nothing to check.")
        return 0
    with open(os.environ["GITHUB_EVENT_PATH"], encoding="utf-8") as handle:
        event = json.load(handle)
    pull = event["pull_request"]
    title = pull.get("title") or ""
    body = pull.get("body") or ""
    commits = read_commits(pull["base"]["sha"], pull["head"]["sha"])
    commit_found = commit_violations(commits)
    text_found = text_violations(title, body)
    for line in commit_found + text_found:
        print(f"::error::{line}", file=sys.stderr)
    if commit_found:
        print(COMMIT_HELP, file=sys.stderr)
    if text_found:
        print(TEXT_HELP, file=sys.stderr)
    if commit_found or text_found:
        return 1
    print(f"Checked {len(commits)} commits and the pull request text: no AI attribution.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
