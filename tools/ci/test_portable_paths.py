import pathlib
import re
import subprocess
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
CHARACTERS = re.compile(r'[<>:"|?*\\\x00-\x1f]|[. ]$')
RESERVED = re.compile(r"(?i)(con|prn|aux|nul|com[1-9]|lpt[1-9])(\..*)?")


def rejected_by_windows(path):
    return any(CHARACTERS.search(part) or RESERVED.fullmatch(part) for part in path.split("/"))


class PortablePathsTest(unittest.TestCase):
    def test_names_windows_cannot_create_are_rejected(self):
        for path in ("docs/load(_:).md", "a/what?.txt", "a/trailing./b", "a/trailing ", "src/Aux.cc", "nul"):
            self.assertTrue(rejected_by_windows(path), path)
        for path in (".github/workflows/ci.yml", "docs/LuxPlayer-load-_.md", "src/console.cc"):
            self.assertFalse(rejected_by_windows(path), path)

    def test_every_tracked_path_can_be_checked_out_on_windows(self):
        listing = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, check=True,
                                 capture_output=True, text=True, encoding="utf-8").stdout
        self.assertEqual([path for path in listing.split("\0") if path and rejected_by_windows(path)], [])


if __name__ == "__main__":
    unittest.main()
