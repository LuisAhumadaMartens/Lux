import hashlib
import io
import pathlib
import stat
import sys
import tempfile
import unittest
import zipfile


sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import bootstrap_gradle_wrapper as bootstrap


FAKE_GRADLE = """#!/bin/sh
mkdir -p gradle/wrapper
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("gradle/wrapper/gradle-wrapper.jar", "w") as jar:
    jar.writestr("org/gradle/wrapper/GradleWrapperMain.class", b"class")
PY
"""

BROKEN_GRADLE = """#!/bin/sh
mkdir -p gradle/wrapper
python3 -c "import zipfile; zipfile.ZipFile('gradle/wrapper/gradle-wrapper.jar', 'w').writestr('x', b'y')"
"""


def distribution(script):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w") as bundle:
        info = zipfile.ZipInfo("gradle-9.9.9/bin/gradle")
        info.external_attr = (stat.S_IFREG | 0o755) << 16
        bundle.writestr(info, script)
    return buffer.getvalue()


def write_project(root, url, digest):
    properties = root / bootstrap.WRAPPER_PROPERTIES
    properties.parent.mkdir(parents=True)
    escaped = url.replace(":", "\\:")
    properties.write_text(
        f"distributionUrl={escaped}\ndistributionSha256Sum={digest}\n", encoding="utf-8"
    )


class BootstrapTest(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory()
        self.addCleanup(self.scratch.cleanup)
        self.root = pathlib.Path(self.scratch.name)
        self.project = self.root / "project"
        self.cache = self.root / "cache"
        self.url = bootstrap.DISTRIBUTION_PREFIX + "gradle-9.9.9-bin.zip"

    def fetcher(self, payload, calls=None):
        def fetch(url, destination):
            self.assertEqual(url, self.url)
            if calls is not None:
                calls.append(url)
            destination.write_bytes(payload)

        return fetch

    def test_reads_escaped_properties(self):
        write_project(self.project, self.url, "a" * 64)
        self.assertEqual(bootstrap.pinned_distribution(self.project), (self.url, "a" * 64))

    def test_rejects_foreign_distribution_host(self):
        write_project(self.project, "https://example.com/gradle-9.9.9-bin.zip", "a" * 64)
        with self.assertRaises(bootstrap.BootstrapError):
            bootstrap.pinned_distribution(self.project)

    def test_rejects_missing_checksum(self):
        write_project(self.project, self.url, "")
        with self.assertRaises(bootstrap.BootstrapError):
            bootstrap.pinned_distribution(self.project)

    @unittest.skipIf(sys.platform == "win32", "the fake Gradle uses a POSIX shebang")
    def test_generates_jar_from_verified_distribution(self):
        payload = distribution(FAKE_GRADLE)
        write_project(self.project, self.url, hashlib.sha256(payload).hexdigest())
        created = bootstrap.bootstrap(self.project, self.cache, self.fetcher(payload))
        self.assertTrue(created)
        jar = self.project / bootstrap.WRAPPER_JAR
        with zipfile.ZipFile(jar) as bundle:
            self.assertIn(bootstrap.WRAPPER_MAIN_CLASS, bundle.namelist())

    def test_checksum_mismatch_leaves_no_jar(self):
        payload = distribution(FAKE_GRADLE)
        write_project(self.project, self.url, "0" * 64)
        with self.assertRaises(bootstrap.BootstrapError):
            bootstrap.bootstrap(self.project, self.cache, self.fetcher(payload))
        self.assertFalse((self.project / bootstrap.WRAPPER_JAR).exists())
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_existing_jar_is_left_alone(self):
        write_project(self.project, self.url, "a" * 64)
        jar = self.project / bootstrap.WRAPPER_JAR
        jar.write_bytes(b"existing")
        calls = []
        created = bootstrap.bootstrap(self.project, self.cache, self.fetcher(b"", calls))
        self.assertFalse(created)
        self.assertEqual(jar.read_bytes(), b"existing")
        self.assertEqual(calls, [])

    @unittest.skipIf(sys.platform == "win32", "the fake Gradle uses a POSIX shebang")
    def test_cached_distribution_is_not_downloaded_again(self):
        payload = distribution(FAKE_GRADLE)
        write_project(self.project, self.url, hashlib.sha256(payload).hexdigest())
        calls = []
        bootstrap.bootstrap(self.project, self.cache, self.fetcher(payload, calls))
        (self.project / bootstrap.WRAPPER_JAR).unlink()
        bootstrap.bootstrap(self.project, self.cache, self.fetcher(payload, calls))
        self.assertEqual(len(calls), 1)
        self.assertTrue((self.project / bootstrap.WRAPPER_JAR).is_file())

    @unittest.skipIf(sys.platform == "win32", "the fake Gradle uses a POSIX shebang")
    def test_rejects_jar_without_wrapper_main(self):
        payload = distribution(BROKEN_GRADLE)
        write_project(self.project, self.url, hashlib.sha256(payload).hexdigest())
        with self.assertRaises(bootstrap.BootstrapError):
            bootstrap.bootstrap(self.project, self.cache, self.fetcher(payload))
        self.assertFalse((self.project / bootstrap.WRAPPER_JAR).exists())

    def test_rejects_archive_member_outside_destination(self):
        archive = self.root / "evil.zip"
        with zipfile.ZipFile(archive, "w") as bundle:
            bundle.writestr("../escape.txt", b"x")
        target = self.root / "target"
        target.mkdir()
        with self.assertRaises(bootstrap.BootstrapError):
            bootstrap.extract(archive, target)
        self.assertFalse((self.root / "escape.txt").exists())

    def test_main_reports_failure_with_status_one(self):
        write_project(self.project, "https://example.com/x.zip", "a" * 64)
        self.assertEqual(bootstrap.main([str(self.project), "--cache", str(self.cache)]), 1)


if __name__ == "__main__":
    unittest.main()
