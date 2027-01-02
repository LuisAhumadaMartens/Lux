import argparse
import json
import re
from urllib.error import HTTPError
from urllib.request import urlopen


CHROME_STABLE = "https://versionhistory.googleapis.com/v1/chrome/platforms/linux/channels/stable/versions?page_size=100"
CHROME_TESTING = "https://googlechromelabs.github.io/chrome-for-testing"
FIREFOX_DETAILS = "https://product-details.mozilla.org/1.0"
CHROME_VERSION = r"[0-9]+(?:\.[0-9]+){3}"
FIREFOX_VERSION = r"[0-9]+\.[0-9]+(?:\.[0-9]+)?"


def fetch_json(url):
    with urlopen(url, timeout=30) as response:
        return json.load(response)


def previous_versions(current, candidates, pattern):
    if not re.fullmatch(pattern, current):
        raise ValueError(f"invalid stable release version {current!r}")
    previous_major = int(current.split(".")[0]) - 1
    return sorted(
        {version for version in candidates
         if re.fullmatch(pattern, version) and int(version.split(".")[0]) == previous_major},
        key=lambda version: tuple(map(int, version.split("."))),
        reverse=True,
    )


def resolve_version(browser, read=fetch_json):
    if browser == "chrome-previous":
        stable = [entry["version"] for entry in read(CHROME_STABLE)["versions"]]
        for version in previous_versions(stable[0], stable, CHROME_VERSION):
            try:
                metadata = read(f"{CHROME_TESTING}/{version}.json")
            except HTTPError as error:
                if error.code != 404:
                    raise
                error.close()
                continue
            downloads = metadata["downloads"]
            if all(any(asset["platform"] == "linux64" for asset in downloads.get(kind, []))
                   for kind in ("chrome", "chromedriver")):
                return version
    else:
        releases = read(f"{FIREFOX_DETAILS}/firefox_versions.json")
        if browser == "firefox-esr":
            version = releases["FIREFOX_ESR"]
            if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+esr", version):
                raise ValueError(f"invalid Firefox ESR version {version!r}")
            return version
        major = read(f"{FIREFOX_DETAILS}/firefox_history_major_releases.json")
        patches = read(f"{FIREFOX_DETAILS}/firefox_history_stability_releases.json")
        versions = previous_versions(releases["LATEST_FIREFOX_VERSION"], major.keys() | patches.keys(), FIREFOX_VERSION)
        if versions:
            return versions[0]
    raise ValueError(f"no Linux download for {browser}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("browser", choices=["chrome-previous", "firefox-previous", "firefox-esr"])
    print(resolve_version(parser.parse_args().browser))


if __name__ == "__main__":
    main()
