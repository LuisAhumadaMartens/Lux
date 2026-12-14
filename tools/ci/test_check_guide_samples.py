import pathlib
import tempfile
import unittest

import check_guide_samples

ROOT = pathlib.Path(__file__).resolve().parents[2]


def write(root, relative, text):
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


class GuideSamplesTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = pathlib.Path(self.directory.name)

    def problems(self):
        return check_guide_samples.check(
            self.root, sorted((self.root / "docs").rglob("*.md")))

    def test_matching_sample_passes(self):
        write(self.root, "src/a.cc", "int main() {}\n")
        write(self.root, "docs/g.md",
              "# G\n\n```cpp title=\"src/a.cc\"\nint main() {}\n```\n")
        self.assertEqual(self.problems(), [])

    def test_drifted_sample_fails(self):
        write(self.root, "src/a.cc", "int main() { return 1; }\n")
        write(self.root, "docs/g.md",
              "# G\n\n```cpp title=\"src/a.cc\"\nint main() {}\n```\n")
        self.assertEqual(self.problems(),
                         ["docs/g.md:3: sample differs from src/a.cc"])

    def test_missing_file_fails(self):
        write(self.root, "docs/g.md",
              "# G\n\n```cpp title=\"src/gone.cc\"\nint x;\n```\n")
        self.assertEqual(self.problems(),
                         ["docs/g.md:3: sample src/gone.cc does not exist"])

    def test_untitled_blocks_are_ignored(self):
        write(self.root, "docs/g.md", "# G\n\n```sh\nls\n```\n")
        self.assertEqual(self.problems(), [])

    def test_every_titled_block_in_a_guide_is_checked(self):
        write(self.root, "src/a.cc", "a\n")
        write(self.root, "src/b.cc", "b\n")
        write(self.root, "docs/g.md",
              "```cpp title=\"src/a.cc\"\na\n```\n\n"
              "```cpp title=\"src/b.cc\"\nx\n```\n")
        self.assertEqual(self.problems(),
                         ["docs/g.md:5: sample differs from src/b.cc"])

    def test_repository_guides_match_their_samples(self):
        guides = sorted((ROOT / "docs").rglob("*.md"))
        self.assertEqual(check_guide_samples.check(ROOT, guides), [])
        titled = [
            guide for guide in guides
            if check_guide_samples.samples(guide.read_text(encoding="utf-8"))
        ]
        self.assertTrue(titled)


if __name__ == "__main__":
    unittest.main()
