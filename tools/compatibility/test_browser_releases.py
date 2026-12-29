import unittest
from urllib.error import HTTPError

import browser_releases as releases


class BrowserReleaseTest(unittest.TestCase):
    def test_chrome_selects_newest_previous_stable_with_both_linux_assets(self):
        versions = ["161.0.1.1", "160.0.1.1", "160.0.1.9", "160.0.1.11", "160.0.1.12", "159.0.2.20"]

        def read(url):
            if url == releases.CHROME_STABLE:
                return {"versions": [{"version": version} for version in versions]}
            if url.endswith("160.0.1.12.json"):
                raise HTTPError(url, 404, "not published", {}, None)
            assets = [{"platform": "linux64"}]
            return {"downloads": {"chrome": assets, "chromedriver": assets if url.endswith("1.11.json") else []}}

        self.assertEqual(releases.resolve_version("chrome-previous", read), "160.0.1.11")

    def test_firefox_selects_previous_stable_patch_and_current_esr(self):
        data = {
            "firefox_versions.json": {"LATEST_FIREFOX_VERSION": "163.0.1", "FIREFOX_ESR": "153.9.0esr"},
            "firefox_history_major_releases.json": {"162.0": "", "163.0": ""},
            "firefox_history_stability_releases.json": {"162.0.2": "", "162.0.10": "", "162.0b1": "", "163.0.1": ""},
        }

        def read(url):
            return data[url.rsplit("/", 1)[-1]]

        self.assertEqual(releases.resolve_version("firefox-previous", read), "162.0.10")
        self.assertEqual(releases.resolve_version("firefox-esr", read), "153.9.0esr")

    def test_does_not_pass_off_an_older_milestone_as_previous(self):
        def read(_url):
            return {"versions": [{"version": "161.0.1.1"}, {"version": "159.0.1.1"}]}

        with self.assertRaisesRegex(ValueError, "no Linux download"):
            releases.resolve_version("chrome-previous", read)
