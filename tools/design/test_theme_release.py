import contextlib
import io
import json
import pathlib
import stat
import tarfile
import tempfile
import unittest

import theme_release

PLATFORMS = list(theme_release.PLATFORMS)


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


class ThemeReleaseTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name).resolve()
        self.output = self.root / "assets"
        self.log = self.root / "tool.log"
        themes = [{"id": "cat.example.one", "path": "one"}, {"id": "cat.example.two", "path": "two"}]
        write(self.root / "themes/index.json", json.dumps({"format": 1, "themes": themes}))
        for theme, version in zip(themes, ("1.0.0", "2.1.0-rc.1")):
            self.manifest(theme["path"], {"id": theme["id"], "version": version})
            write(self.root / f"themes/{theme['path']}.luxtheme", f"bundle of {theme['path']}")
            write(self.root / f"themes/{theme['path']}.luxc", f"compiled {theme['path']}")
        write(self.root / "LICENSE", "licence of Lux")

    def manifest(self, folder, document):
        write(self.root / f"themes/{folder}/theme.json", json.dumps(document))

    def tool(self, rejected="nothing", packed=None):
        script = write(
            self.root / "tool.sh",
            "#!/bin/sh\n"
            f"echo \"$@\" >> '{self.log}'\n"
            "if [ \"$1\" = pack ]; then\n"
            + (f"  printf '%s' '{packed}' > \"$4\"\n" if packed else
               "  printf 'bundle of %s' \"$(basename \"$5\")\" > \"$4\"\n")
            + "  exit 0\nfi\n"
            "if [ \"$1\" = compile ]; then\n"
            "  printf 'compiled %s' \"$(basename \"$5\")\" > \"$4\"\n"
            "  exit 0\nfi\n"
            f"case \"$3\" in *'{rejected}'*) echo 'error [theme.broken] /x: broken' >&2; exit 1;; esac\n"
            "exit 0\n")
        script.chmod(script.stat().st_mode | stat.S_IXUSR)
        return str(script)

    def build_assets(self, platforms=PLATFORMS):
        theme_release.build_bundles(self.root, self.tool(), self.output)
        for platform in platforms:
            theme_release.pack_host_tool(self.root, self.tool(), {}, platform, self.output)

    def test_each_official_theme_gives_one_bundle_named_after_its_id_and_version(self):
        theme_release.build_bundles(self.root, self.tool(), self.output)
        self.assertEqual(sorted(path.name for path in self.output.iterdir()),
                         ["cat.example.one-1.0.0.luxtheme", "cat.example.two-2.1.0-rc.1.luxtheme"])

    def test_the_repository_themes_have_release_names(self):
        names = theme_release.bundle_assets(theme_release.ROOT)
        entries, problems = theme_release.check_themes.read_index(theme_release.ROOT)
        self.assertEqual(problems, [])
        self.assertEqual(len(names), len(entries))
        self.assertIn("cat.lux.theme.classic-", " ".join(names))

    def test_bundles_are_the_committed_bytes_and_are_checked_strictly(self):
        theme_release.build_bundles(self.root, self.tool(), self.output)
        asset = self.output / "cat.example.one-1.0.0.luxtheme"
        self.assertEqual(asset.read_bytes(), (self.root / "themes/one.luxtheme").read_bytes())
        self.assertIn(f"check --strict {asset}", self.log.read_text(encoding="utf-8"))

    def test_a_stale_committed_bundle_stops_the_release(self):
        with self.assertRaisesRegex(theme_release.ReleaseError, "out of date"):
            theme_release.build_bundles(self.root, self.tool(packed="newer"), self.output)
        self.assertFalse(self.output.exists())

    def test_a_bundle_the_tool_rejects_stops_the_release(self):
        with self.assertRaisesRegex(theme_release.ReleaseError, "theme.broken"):
            theme_release.build_bundles(self.root, self.tool(rejected=".luxtheme"), self.output)

    def test_a_version_that_cannot_name_a_file_is_refused(self):
        for version in (None, 1, "1.0", "1.0.0/..", "1.0.0 "):
            with self.subTest(version=version):
                self.manifest("one", {"id": "cat.example.one", "version": version})
                with self.assertRaisesRegex(theme_release.ReleaseError, "no usable version"):
                    theme_release.bundle_assets(self.root)

    def vcpkg_build(self):
        build = self.root / "build"
        installed = build / "vcpkg_installed"
        write(installed / "vcpkg/info/abseil_1.0_x64-linux.list",
              "x64-linux/\nx64-linux/lib/libabsl_base.a\nx64-linux/lib/libabsl_strings.a\n")
        write(installed / "vcpkg/info/openssl_3.0_x64-linux.list", "x64-linux/lib/libcrypto.a\n")
        write(installed / "vcpkg/info/ffmpeg_9.0_x64-linux.list", "x64-linux/lib/libavcodec.a\n")
        return build

    def test_licences_follow_the_libraries_on_the_link_line(self):
        build = self.vcpkg_build()
        command = (": && /usr/bin/c++ -O3 main.cc.o -o lux-theme liblux_theme_tool.a "
                   "vcpkg_installed/x64-linux/lib/libabsl_base.a "
                   f"'{build}/vcpkg_installed/x64-linux/lib/libabsl_strings.a' "
                   "vcpkg_installed/x64-linux/lib/libcrypto.a -ldl && :")
        share = build / "vcpkg_installed/x64-linux/share"
        self.assertEqual(theme_release.linked_ports(command, build), {
            "abseil": share / "abseil/copyright",
            "openssl": share / "openssl/copyright",
        })

    def test_a_shared_library_from_vcpkg_stops_the_release(self):
        for library in ("libavcodec.so.62", "libavcodec.dylib"):
            with self.subTest(library=library):
                with self.assertRaisesRegex(theme_release.ReleaseError, "shared library"):
                    theme_release.linked_ports(
                        f"c++ vcpkg_installed/x64-linux/lib/{library}", self.vcpkg_build())

    def test_a_library_no_port_owns_stops_the_release(self):
        with self.assertRaisesRegex(theme_release.ReleaseError, "no vcpkg port"):
            theme_release.linked_ports("c++ vcpkg_installed/x64-linux/lib/libunknown.a", self.vcpkg_build())

    def test_the_host_tool_archive_carries_the_licences_and_is_reproducible(self):
        licences = {"abseil": write(self.root / "abseil-copyright", "licence of Abseil")}
        tool = self.tool()
        theme_release.pack_host_tool(self.root, tool, licences, "linux-x64", self.output)
        archive = self.output / "lux-theme-linux-x64.tar.gz"
        first = archive.read_bytes()
        theme_release.pack_host_tool(self.root, tool, licences, "linux-x64", self.output)
        self.assertEqual(archive.read_bytes(), first)
        with tarfile.open(archive) as packed:
            self.assertEqual(
                {member.name: member.mode for member in packed.getmembers()},
                {
                    "lux-theme-linux-x64/lux-theme": 0o755,
                    "lux-theme-linux-x64/LICENSE": 0o644,
                    "lux-theme-linux-x64/licences/abseil.txt": 0o644,
                })
            self.assertEqual(packed.extractfile("lux-theme-linux-x64/licences/abseil.txt").read(),
                             b"licence of Abseil")

    def test_a_linked_port_without_a_licence_text_stops_the_release(self):
        with self.assertRaisesRegex(theme_release.ReleaseError, "no licence text for abseil"):
            theme_release.pack_host_tool(
                self.root, self.tool(), {"abseil": self.root / "absent"}, "linux-x64", self.output)

    def test_the_checksum_list_covers_exactly_the_attached_files(self):
        self.build_assets()
        theme_release.seal(self.root, self.output, PLATFORMS)
        listed = dict(
            reversed(line.split("  ")) for line in
            (self.output / theme_release.CHECKSUMS).read_text(encoding="utf-8").splitlines())
        self.assertEqual(set(listed), {
            "cat.example.one-1.0.0.luxtheme", "cat.example.two-2.1.0-rc.1.luxtheme",
            "lux-theme-linux-x64.tar.gz", "lux-theme-macos-arm64.tar.gz"})
        for name, value in listed.items():
            self.assertEqual(value, theme_release.digest(self.output / name))
        theme_release.verify(self.root, self.output, PLATFORMS)

    def test_a_missing_extra_or_altered_asset_cannot_be_sealed(self):
        cases = (
            ("lux-theme-macos-arm64.tar.gz is missing",
             lambda: (self.output / "lux-theme-macos-arm64.tar.gz").unlink()),
            ("cat.example.one-1.0.0.luxtheme is missing",
             lambda: (self.output / "cat.example.one-1.0.0.luxtheme").unlink()),
            ("notes.txt is not a release asset", lambda: write(self.output / "notes.txt", "x")),
            ("differs from themes/one.luxtheme",
             lambda: write(self.output / "cat.example.one-1.0.0.luxtheme", "altered")),
        )
        for message, spoil in cases:
            with self.subTest(message=message):
                self.build_assets()
                spoil()
                with self.assertRaisesRegex(theme_release.ReleaseError, message):
                    theme_release.seal(self.root, self.output, PLATFORMS)
                for path in self.output.iterdir():
                    path.unlink()

    def test_verification_needs_a_matching_checksum_list(self):
        self.build_assets()
        with self.assertRaisesRegex(theme_release.ReleaseError, "is missing"):
            theme_release.verify(self.root, self.output, PLATFORMS)
        theme_release.seal(self.root, self.output, PLATFORMS)
        write(self.output / "lux-theme-linux-x64.tar.gz", "swapped")
        with self.assertRaisesRegex(theme_release.ReleaseError, "does not match"):
            theme_release.verify(self.root, self.output, PLATFORMS)

    def test_the_command_line_reports_a_failure_in_its_exit_status(self):
        errors = io.StringIO()
        with contextlib.redirect_stderr(errors):
            status = theme_release.main(
                ["verify", "--platform", "linux-x64", "--output", str(self.root / "themes")])
        self.assertEqual(status, 1)
        self.assertIn("is missing", errors.getvalue())


if __name__ == "__main__":
    unittest.main()
