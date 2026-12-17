import contextlib
import hashlib
import io
import pathlib
import plistlib
import tempfile
import unittest
import zipfile

import package_xcframework


class PackageXcframeworkTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.base = pathlib.Path(self.directory.name)
        self.root = self.base / "root"
        self.root.mkdir()
        (self.root / "LICENSE").write_text("Apache License\n", encoding="utf-8")
        (self.root / "THIRD_PARTY.md").write_text("# Notices\n", encoding="utf-8")
        self.framework = self.base / "Lux.xcframework"
        slice_directory = self.framework / "ios-arm64" / "Lux.framework"
        slice_directory.mkdir(parents=True)
        (slice_directory / "Lux").write_bytes(b"archive")
        (slice_directory / "Info.plist").write_bytes(b"plist")
        with (self.framework / "Info.plist").open("wb") as file:
            plistlib.dump({"AvailableLibraries": [
                {"LibraryIdentifier": "ios-arm64", "LibraryPath": "Lux.framework"}]}, file)
        self.output = self.base / "out"

    def tearDown(self):
        self.directory.cleanup()

    def test_archives_the_framework_with_its_notices_and_writes_the_checksum(self):
        archive, digest = package_xcframework.package(self.framework, self.output, self.root)
        with zipfile.ZipFile(archive) as packed:
            self.assertEqual(packed.namelist(), [
                "LICENSE", "THIRD_PARTY.md", "Lux.xcframework/Info.plist",
                "Lux.xcframework/ios-arm64/Lux.framework/Info.plist",
                "Lux.xcframework/ios-arm64/Lux.framework/Lux"])
        self.assertEqual(digest, hashlib.sha256(archive.read_bytes()).hexdigest())
        self.assertEqual((self.output / "Lux.xcframework.zip.sha256").read_text(encoding="utf-8"),
                         f"{digest}  Lux.xcframework.zip\n")

    def test_the_archive_is_the_same_on_every_run(self):
        _, first = package_xcframework.package(self.framework, self.output, self.root)
        _, second = package_xcframework.package(self.framework, self.base / "again", self.root)
        self.assertEqual(first, second)

    def test_a_missing_or_empty_notice_fails(self):
        for legal in package_xcframework.LEGAL_FILES:
            with self.subTest(legal=legal):
                path = self.root / legal
                text = path.read_text(encoding="utf-8")
                path.write_text("", encoding="utf-8")
                with self.assertRaisesRegex(package_xcframework.PackageError, legal):
                    package_xcframework.package(self.framework, self.output, self.root)
                path.unlink()
                with self.assertRaisesRegex(package_xcframework.PackageError, legal):
                    package_xcframework.package(self.framework, self.output, self.root)
                path.write_text(text, encoding="utf-8")

    def test_a_framework_missing_a_listed_slice_fails(self):
        with (self.framework / "Info.plist").open("wb") as file:
            plistlib.dump({"AvailableLibraries": [
                {"LibraryIdentifier": "tvos-arm64", "LibraryPath": "Lux.framework"}]}, file)
        with self.assertRaisesRegex(package_xcframework.PackageError, "tvos-arm64"):
            package_xcframework.package(self.framework, self.output, self.root)

    def test_main_reports_a_missing_framework(self):
        error = io.StringIO()
        with contextlib.redirect_stderr(error):
            status = package_xcframework.main([str(self.base / "Missing.xcframework"), str(self.output),
                                               "--root", str(self.root)])
        self.assertEqual(status, 1)
        self.assertIn("Info.plist", error.getvalue())


if __name__ == "__main__":
    unittest.main()
