import json
import os


def run_apple_jobs(event, base_ref, labels):
    return event != "pull_request" or base_ref == "main" or "full-ci" in labels


def main():
    labels = json.loads(os.environ["PR_LABELS"]) or []
    run = run_apple_jobs(os.environ["EVENT"], os.environ["BASE_REF"], labels)
    print(f"run={'true' if run else 'false'}")


if __name__ == "__main__":
    main()
