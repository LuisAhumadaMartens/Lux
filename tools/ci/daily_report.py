import argparse
import datetime
import html
import json
import os
import re
import sys
import urllib.error
import urllib.parse
import urllib.request
import zoneinfo

import main_health

ENDPOINT = "https://api.resend.com/emails"
SENDER = "Lux Dev <dev@mail.lux.cat>"
USER_AGENT = "lux-daily-report"
TIMEOUT_SECONDS = 30
TESTS_REPORTED = 5
PACIFIC = zoneinfo.ZoneInfo("America/Los_Angeles")
WINDOW = datetime.timedelta(hours=24)
WAITING = datetime.timedelta(hours=48)
LIST_LIMIT = "500"
ATTENTION_LABELS = frozenset({"ci-health", "type:bug", "dependencies", "duet"})
FOLLOW_UP = re.compile(r"^follow[- ]?ups?\b", re.IGNORECASE)
MILESTONE_ORDER = re.compile(r"^M(\d+)\b")
NO_MILESTONE = "No milestone"
ALERT_KINDS = (
    ("Code scanning", "code-scanning", {"ref": "refs/heads/main"}),
    ("Dependabot", "dependabot", {}),
    ("Secret scanning", "secret-scanning", {}),
)
PR_FIELDS = "number,title,url,isDraft,createdAt,closedAt,mergedAt,milestone"
ISSUE_FIELDS = "number,title,url,createdAt,closedAt,milestone,labels,author"


def parse_time(value):
    return datetime.datetime.fromisoformat(value.replace("Z", "+00:00"))


def in_window(value, start, end):
    return bool(value) and start <= parse_time(value) <= end


def plural(count, singular, many=None):
    return f"{count} {singular if count == 1 else many or singular + 's'}"


def milestone_title(item):
    milestone = item.get("milestone")
    return milestone["title"] if milestone else NO_MILESTONE


def milestone_key(title):
    if title == NO_MILESTONE:
        return (2, 0, title)
    match = MILESTONE_ORDER.match(title)
    return (0, int(match.group(1)), title) if match else (1, 0, title)


def fetch_list(runner, noun, repository, state, fields, since=None):
    arguments = [noun, "list", "--repo", repository, "--state", state, "--limit", LIST_LIMIT,
                 "--json", fields]
    if since is not None:
        arguments += ["--search", "updated:>=" + since.strftime("%Y-%m-%dT%H:%M:%SZ")]
    return json.loads(runner(arguments).stdout or "[]")


def fetch_milestones(runner, repository):
    return main_health.api_items(
        runner, f"repos/{repository}/milestones?state=open&per_page=100",
        ".[] | {title, open_issues, closed_issues} | tojson")


def fetch_alert_dates(runner, repository, kind, parameters):
    query = urllib.parse.urlencode({"state": "open", "per_page": 100, **parameters})
    result = runner(["api", "--paginate", f"repos/{repository}/{kind}/alerts?{query}",
                     "--jq", ".[].created_at"], check=False)
    if result.returncode != 0:
        return None
    return [parse_time(line) for line in result.stdout.splitlines() if line.strip()]


def collect(runner, repository, now):
    start = now - WINDOW
    health = main_health.collect(runner, repository, "main")
    return {
        "now": now,
        "start": start,
        "health": health,
        "alerts": {name: fetch_alert_dates(runner, repository, kind, parameters)
                   for name, kind, parameters in ALERT_KINDS},
        "pull_requests": fetch_list(runner, "pr", repository, "all", PR_FIELDS, start),
        "open_pull_requests": fetch_list(runner, "pr", repository, "open", PR_FIELDS),
        "issues": fetch_list(runner, "issue", repository, "all", ISSUE_FIELDS, start),
        "milestones": fetch_milestones(runner, repository),
    }


def pull_request_status(pull_request, start, end):
    opened = in_window(pull_request["createdAt"], start, end)
    merged = in_window(pull_request.get("mergedAt"), start, end)
    closed = (not pull_request.get("mergedAt")
              and in_window(pull_request.get("closedAt"), start, end))
    if merged:
        return "opened and merged" if opened else "merged"
    if closed:
        return "opened and closed" if opened else "closed"
    return "opened" if opened else None


def issue_labels(issue):
    return {label["name"] for label in issue.get("labels", [])}


def needs_attention(issue):
    labels = issue_labels(issue)
    author = issue.get("author") or {}
    return (bool(author.get("is_bot"))
            or bool(labels & ATTENTION_LABELS)
            or any("security" in label for label in labels)
            or bool(FOLLOW_UP.match(issue["title"])))


def item(text, url=None):
    return {"text": text, "url": url}


def group(title, items):
    return {"title": title, "items": items}


def section(heading, paragraphs=(), groups=()):
    return {"heading": heading, "paragraphs": list(paragraphs), "groups": list(groups)}


def link_item(entry, suffix=""):
    return item(f"#{entry['number']} {entry['title']}{suffix}", entry["url"])


def new_alert_count(alerts, start, end):
    return sum(1 for dates in alerts.values() if dates
               for created in dates if start <= created <= end)


def alert_summary(alerts):
    parts = []
    total = 0
    for name, dates in alerts.items():
        if dates is None:
            parts.append(f"{name} not readable with this token")
        else:
            total += len(dates)
            parts.append(f"{name} {len(dates)}")
    return total, ", ".join(parts)


def main_status(health):
    failing = len(health["failing"])
    if failing:
        return f"failing, {failing} of {failing + len(health['passing'])} workflows"
    if health["passing"]:
        return f"passing, {plural(len(health['passing']), 'workflow')}"
    return "no completed workflow runs yet"


def failing_items(health):
    items = []
    for entry in health["failing"]:
        run = entry["run"]
        jobs = ", ".join(entry["jobs"])
        suffix = f": {jobs}" if jobs else ""
        items.append(item(f"{entry['name']} failed on {run['head_sha'][:7]}{suffix}",
                          run["html_url"]))
        items += [item(f"test: {name}") for name in entry["tests"][:TESTS_REPORTED]]
        hidden = len(entry["tests"]) - TESTS_REPORTED
        if hidden > 0:
            items.append(item(f"and {plural(hidden, 'more failing test')}"))
    return items


def milestone_groups(entries, status_of):
    grouped = {}
    for entry in entries:
        status = status_of(entry)
        if status:
            grouped.setdefault(milestone_title(entry), []).append((entry, status))
    return [group(title, [link_item(entry, f" ({status})")
                          for entry, status in sorted(grouped[title],
                                                      key=lambda pair: pair[0]["number"])])
            for title in sorted(grouped, key=milestone_key)]


def pull_request_section(data):
    start, end = data["start"], data["now"]
    groups = milestone_groups(data["pull_requests"],
                              lambda entry: pull_request_status(entry, start, end))
    paragraphs = [] if groups else ["No pull request was opened, merged or closed."]
    return section("Pull requests", paragraphs, groups)


def issue_section(data):
    start, end = data["start"], data["now"]
    opened = [issue for issue in data["issues"] if in_window(issue["createdAt"], start, end)]
    closed = [issue for issue in data["issues"] if in_window(issue.get("closedAt"), start, end)]
    flagged = [issue for issue in opened if needs_attention(issue)]
    plain = [issue for issue in opened if not needs_attention(issue)]
    groups = [group(title, [link_item(issue) for issue in sorted(issues, key=number_of)])
              for title, issues in (("Opened by automation or agents, or needing a look", flagged),
                                    ("Opened", plain), ("Closed", closed)) if issues]
    paragraphs = [] if groups else ["No issue was opened or closed."]
    return section("Issues", paragraphs, groups)


def number_of(entry):
    return entry["number"]


def milestone_progress(data):
    start, end = data["start"], data["now"]
    changes = {}
    entries = data["issues"] + data["pull_requests"]
    for entry in entries:
        title = milestone_title(entry)
        counts = changes.setdefault(title, {"opened": 0, "closed": 0})
        counts["opened"] += in_window(entry["createdAt"], start, end)
        counts["closed"] += in_window(entry.get("closedAt"), start, end)
    items = []
    for milestone in sorted(data["milestones"], key=lambda value: milestone_key(value["title"])):
        closed = milestone["closed_issues"]
        total = closed + milestone["open_issues"]
        change = changes.get(milestone["title"], {"opened": 0, "closed": 0})
        items.append(item(f"{milestone['title']}: {closed} of {total} closed "
                          f"({change['closed']:+d} closed, {change['opened']:+d} opened "
                          "in the last 24 hours)"))
    paragraphs = [] if items else ["No open milestone."]
    return section("Milestone progress", paragraphs, [group(None, items)] if items else [])


def waiting_pull_requests(data):
    waiting = [entry for entry in data["open_pull_requests"]
               if not entry["isDraft"] and data["now"] - parse_time(entry["createdAt"]) > WAITING]
    return sorted(waiting, key=lambda entry: parse_time(entry["createdAt"]))


def queue_section(data):
    queue = data["open_pull_requests"]
    drafts = sum(1 for entry in queue if entry["isDraft"])
    waiting = waiting_pull_requests(data)
    paragraphs = [f"{plural(len(queue), 'open pull request')}, {plural(drafts, 'draft')}, "
                  f"{len(waiting)} waiting more than 48 hours."]
    groups = []
    if waiting:
        groups.append(group("Waiting more than 48 hours", [
            link_item(entry, f" (open {(data['now'] - parse_time(entry['createdAt'])).days} days)")
            for entry in waiting]))
    return section("Open pull request queue", paragraphs, groups)


def security_section(data):
    total, summary = alert_summary(data["alerts"])
    new = new_alert_count(data["alerts"], data["start"], data["now"])
    return section("Security", [f"{plural(total, 'open alert')}: {summary}.",
                                f"{new} new in the last 24 hours."])


def main_section(data):
    health = data["health"]
    paragraphs = [f"Main: {main_status(health)}."]
    if health["passing"]:
        paragraphs.append("Passing: " + ", ".join(health["passing"]) + ".")
    return section("Main health", paragraphs,
                   [group(None, failing_items(health))] if health["failing"] else [])


def attention_section(data):
    start, end = data["start"], data["now"]
    items = []
    health = data["health"]
    if health["failing"]:
        items.append(item("Main is failing: " + ", ".join(
            entry["name"] for entry in health["failing"])))
    new = new_alert_count(data["alerts"], start, end)
    if new:
        items.append(item(f"{plural(new, 'new security alert')} in the last 24 hours"))
    for issue in sorted(data["issues"], key=number_of):
        if in_window(issue["createdAt"], start, end) and needs_attention(issue):
            items.append(link_item(issue, " (opened)"))
    return section("Needs attention", [], [group(None, items)]) if items else None


def summary_section(data):
    start, end = data["start"], data["now"]
    statuses = [pull_request_status(entry, start, end) for entry in data["pull_requests"]]
    merged = sum(1 for status in statuses if status and "merged" in status)
    closed = sum(1 for status in statuses if status and "closed" in status)
    opened = sum(1 for status in statuses if status and status.startswith("opened"))
    issues = data["issues"]
    issues_opened = sum(1 for entry in issues if in_window(entry["createdAt"], start, end))
    issues_closed = sum(1 for entry in issues if in_window(entry.get("closedAt"), start, end))
    total, _ = alert_summary(data["alerts"])
    new = new_alert_count(data["alerts"], start, end)
    queue = data["open_pull_requests"]
    lines = [
        f"Main: {main_status(data['health'])}",
        f"Security: {plural(total, 'open alert')}, {new} new",
        f"Pull requests: {opened} opened, {merged} merged, {closed} closed unmerged; "
        f"{len(queue)} open, {len(waiting_pull_requests(data))} waiting more than 48 hours",
        f"Issues: {issues_opened} opened, {issues_closed} closed",
        f"Milestones: {plural(len(data['milestones']), 'open milestone')}",
    ]
    return section("Totals", [], [group(None, [item(line) for line in lines])])


def subject_for(data):
    local = data["now"].astimezone(PACIFIC)
    start, end = data["start"], data["now"]
    merged = sum(1 for entry in data["pull_requests"]
                 if in_window(entry.get("mergedAt"), start, end))
    parts = ["main failing" if data["health"]["failing"] else "main passing",
             plural(merged, "pull request") + " merged"]
    new = new_alert_count(data["alerts"], start, end)
    if new:
        parts.append(plural(new, "new security alert"))
    return f"Lux daily report {local.date().isoformat()}: " + ", ".join(parts)


def build_report(data):
    local = data["now"].astimezone(PACIFIC)
    window_start = data["start"].astimezone(PACIFIC)
    title = (f"Lux daily report, {local.strftime('%A')} {local.day} {local.strftime('%B %Y')}")
    stamp = (f"Previous 24 hours, {window_start.strftime('%a %H:%M')} to "
             f"{local.strftime('%a %H:%M')} {local.strftime('%Z')}.")
    sections = [attention_section(data), summary_section(data), main_section(data),
                security_section(data), pull_request_section(data), issue_section(data),
                milestone_progress(data), queue_section(data)]
    return {"subject": subject_for(data), "title": title, "stamp": stamp,
            "sections": [entry for entry in sections if entry]}


def render_text(report):
    lines = [report["title"], report["stamp"], ""]
    for entry in report["sections"]:
        lines += [entry["heading"].upper(), *entry["paragraphs"]]
        for block in entry["groups"]:
            if block["title"]:
                lines.append(block["title"] + ":")
            for line in block["items"]:
                lines.append(f"- {line['text']}" + (f" ({line['url']})" if line["url"] else ""))
        lines.append("")
    return "\n".join(lines).rstrip() + "\n"


def render_markdown(report):
    lines = [f"# {report['title']}", "", report["stamp"], ""]
    for entry in report["sections"]:
        lines += [f"## {entry['heading']}", ""]
        for paragraph in entry["paragraphs"]:
            lines += [paragraph, ""]
        for block in entry["groups"]:
            if block["title"]:
                lines += [f"### {block['title']}", ""]
            for line in block["items"]:
                text = f"[{line['text']}]({line['url']})" if line["url"] else line["text"]
                lines.append(f"- {text}")
            lines.append("")
    return "\n".join(lines).rstrip() + "\n"


def render_html(report):
    parts = ["<!doctype html>", '<html><body style="font-family: sans-serif; max-width: 42em">',
             f"<h1>{html.escape(report['title'])}</h1>", f"<p>{html.escape(report['stamp'])}</p>"]
    for entry in report["sections"]:
        parts.append(f"<h2>{html.escape(entry['heading'])}</h2>")
        parts += [f"<p>{html.escape(paragraph)}</p>" for paragraph in entry["paragraphs"]]
        for block in entry["groups"]:
            if block["title"]:
                parts.append(f"<h3>{html.escape(block['title'])}</h3>")
            parts.append("<ul>")
            for line in block["items"]:
                text = html.escape(line["text"])
                if line["url"]:
                    text = f'<a href="{html.escape(line["url"], quote=True)}">{text}</a>'
                parts.append(f"<li>{text}</li>")
            parts.append("</ul>")
    parts.append("</body></html>")
    return "\n".join(parts) + "\n"


class SendError(Exception):
    pass


def split_recipients(value):
    return [address for address in re.split(r"[,\s]+", value or "") if address]


def send(report, api_key, recipients, opener=urllib.request.urlopen):
    payload = json.dumps({
        "from": SENDER,
        "to": recipients,
        "reply_to": recipients,
        "subject": report["subject"],
        "text": render_text(report),
        "html": render_html(report),
    }).encode()
    request = urllib.request.Request(
        ENDPOINT, data=payload, method="POST",
        headers={"Authorization": f"Bearer {api_key}", "Content-Type": "application/json",
                 "User-Agent": USER_AGENT})
    try:
        with opener(request, timeout=TIMEOUT_SECONDS) as response:
            return response.status
    except urllib.error.HTTPError as error:
        raise SendError(f"the mail service answered HTTP {error.code}") from None
    except (urllib.error.URLError, TimeoutError, OSError):
        raise SendError("the mail service could not be reached") from None


def write_summary(path, report):
    with open(path, "a", encoding="utf-8") as handle:
        handle.write(render_markdown(report))


def main(argv=None, runner=main_health.gh, clock=None, opener=urllib.request.urlopen,
         environment=None):
    environment = os.environ if environment is None else environment
    parser = argparse.ArgumentParser(
        description="Build the daily project report and email it from lux.cat.")
    parser.add_argument("--repository", default=environment.get("GITHUB_REPOSITORY"))
    parser.add_argument("--dry-run", action="store_true")
    arguments = parser.parse_args(argv)
    if not arguments.repository:
        parser.error("--repository or GITHUB_REPOSITORY is required")
    now = clock() if clock else datetime.datetime.now(datetime.timezone.utc)
    report = build_report(collect(runner, arguments.repository, now))
    if arguments.dry_run:
        print(render_text(report), end="")
        return 0
    api_key = environment.get("REPORT_API_KEY", "")
    recipients = split_recipients(environment.get("REPORT_TO"))
    if not api_key or not recipients:
        summary = environment.get("GITHUB_STEP_SUMMARY")
        if summary:
            write_summary(summary, report)
        print("REPORT_API_KEY or REPORT_TO is not set, so the report was not sent"
              + (" and was written to the job summary." if summary else "."))
        return 0
    try:
        status = send(report, api_key, recipients, opener)
    except SendError as error:
        print(f"The report was not sent: {error}.", file=sys.stderr)
        return 1
    print(f"The report was sent (HTTP {status}).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
