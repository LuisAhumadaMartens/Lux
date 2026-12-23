import pathlib
import re
import subprocess
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
INVALID = re.compile(r'[<>:"|?*\x00-\x1f]|[ .]$')
RESERVED = re.compile(r"^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$)", re.IGNORECASE)


class WindowsSafePathsTest(unittest.TestCase):
    def test_tracked_paths_can_be_checked_out_on_windows(self):
        listed = subprocess.run(
            ["git", "ls-files", "-z"], cwd=ROOT, check=True, capture_output=True
        ).stdout.decode("utf-8")
        bad = []
        for path in filter(None, listed.split("\0")):
            for part in path.split("/"):
                if INVALID.search(part) or RESERVED.match(part):
                    bad.append(path)
                    break
        self.assertEqual(bad, [])


if __name__ == "__main__":
    unittest.main()
