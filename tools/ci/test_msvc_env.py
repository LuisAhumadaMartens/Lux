import contextlib
import io
import pathlib
import re
import subprocess
import tempfile
import unittest
from unittest import mock

import msvc_env

BEFORE = {
    "Path": r"C:\llvm\bin;C:\Windows\system32;C:\Windows",
    "TEMP": r"C:\Temp",
    "LUX_CLANG_CL": "C:/llvm/bin/clang-cl.exe",
}
AFTER = {
    "PATH": (r"C:\VS\VC\Tools\MSVC\14.52.35717\bin\HostX64\x64;"
             r"C:\Kits\10\bin\x64;C:\llvm\bin\;c:\windows\System32;"
             r"C:\Windows;C:\VS\VC\Tools\MSVC\14.52.35717\bin\HostX64\x64"),
    "TEMP": r"C:\Temp",
    "LUX_CLANG_CL": "C:/llvm/bin/clang-cl.exe",
    "INCLUDE": r"C:\VS\VC\Tools\MSVC\14.52.35717\include;C:\Kits\10\Include",
    "VCToolsVersion": "14.52.35717",
    "WindowsSDKVersion": "10.0.26100.0\\",
}


def set_text(variables):
    return "".join(f"{name}={value}\r\n" for name, value in variables.items())


class FakeCmd:
    def __init__(self, before, after, log=b"", returncode=0):
        self.before, self.after = before, after
        self.log, self.returncode = log, returncode
        self.commands = []

    def __call__(self, command, **kwargs):
        self.commands.append(command)
        if not isinstance(command, str):
            return subprocess.CompletedProcess(
                command, 0, stdout="C:\\VS\r\n", stderr="")
        output = re.search(r'set > "([^"]+)"', command).group(1)
        variables = self.after if "vcvarsall" in command else self.before
        pathlib.Path(output).write_bytes(
            set_text(variables).encode("utf-16-le"))
        return subprocess.CompletedProcess(command, self.returncode,
                                           stdout=self.log, stderr=b"")


class MsvcEnvTest(unittest.TestCase):
    def test_parses_set_output_and_skips_drive_entries(self):
        parsed = msvc_env.parse_set_output(
            "=C:=C:\\src\r\nA=1=2\r\nEMPTY=\r\n\r\nnot a variable\r\n")
        self.assertEqual(parsed, {"A": "1=2", "EMPTY": ""})

    def test_exports_new_and_changed_variables_but_not_the_path(self):
        changes = msvc_env.environment_changes(BEFORE, AFTER)
        self.assertEqual(changes, {
            "INCLUDE": AFTER["INCLUDE"],
            "VCToolsVersion": "14.52.35717",
            "WindowsSDKVersion": "10.0.26100.0\\",
        })

    def test_names_compare_without_case(self):
        changes = msvc_env.environment_changes({"Temp": "a"}, {"TEMP": "a"})
        self.assertEqual(changes, {})
        changes = msvc_env.environment_changes({"Temp": "a"}, {"TEMP": "b"})
        self.assertEqual(changes, {"TEMP": "b"})

    def test_adds_only_new_path_entries_once_in_order(self):
        entries = msvc_env.new_path_entries(BEFORE, AFTER)
        self.assertEqual(entries, [
            r"C:\VS\VC\Tools\MSVC\14.52.35717\bin\HostX64\x64",
            r"C:\Kits\10\bin\x64",
        ])

    def test_leaves_out_the_cmake_bundled_with_visual_studio(self):
        bundled = (r"C:\VS\Common7\IDE\CommonExtensions\Microsoft\CMake"
                   r"\CMake\bin")
        after = {"PATH": bundled + r";C:\Kits\10\bin\x64;" + BEFORE["Path"]}
        self.assertEqual(msvc_env.new_path_entries(BEFORE, after),
                         [r"C:\Kits\10\bin\x64"])

    def test_path_file_lines_are_reversed_so_the_runner_keeps_the_order(self):
        self.assertEqual(msvc_env.github_path_lines(["a", "b", "c"]),
                         ["c", "b", "a"])

    def test_env_lines_reject_line_breaks(self):
        self.assertEqual(msvc_env.github_env_lines({"A": "1", "B": ""}),
                         ["A=1", "B="])
        with self.assertRaisesRegex(msvc_env.MsvcEnvError, "line break"):
            msvc_env.github_env_lines({"A": "1\n2"})

    def test_selects_the_newest_matching_toolset(self):
        installed = ["14.44.35207", "14.52.35717", "14.52.35720", "14.520.1"]
        self.assertEqual(msvc_env.select_toolset("14.52", installed),
                         "14.52.35720")
        self.assertEqual(msvc_env.select_toolset("14.52.35717", installed),
                         "14.52.35717")

    def test_a_missing_toolset_names_the_installed_ones(self):
        with self.assertRaises(msvc_env.MsvcEnvError) as raised:
            msvc_env.select_toolset("14.60", ["14.52.35717", "14.44.35207"])
        self.assertEqual(
            str(raised.exception),
            "MSVC toolset 14.60 is not installed; installed toolsets: "
            "14.44.35207, 14.52.35717")
        with self.assertRaisesRegex(msvc_env.MsvcEnvError, "installed toolsets: none"):
            msvc_env.select_toolset("14.52", [])
        with self.assertRaisesRegex(msvc_env.MsvcEnvError, "not a version"):
            msvc_env.select_toolset("latest", ["14.52.35717"])

    def install(self, root, versions):
        vswhere = pathlib.Path(root, "vswhere.exe")
        vswhere.write_text("")
        for version in versions:
            pathlib.Path(root, "VS", "VC", "Tools", "MSVC", version).mkdir(
                parents=True)
        return vswhere

    def run_main(self, root, fake, toolset="14.52"):
        env_file = pathlib.Path(root, "env")
        path_file = pathlib.Path(root, "path")
        out, err = io.StringIO(), io.StringIO()
        vswhere = self.install(root, ["14.52.35717"])
        fake_vswhere = mock.patch.object(msvc_env, "VSWHERE", vswhere)
        run = mock.patch.object(msvc_env.subprocess, "run", side_effect=fake)
        installation = mock.patch.object(
            msvc_env, "find_installation", return_value=str(pathlib.Path(root, "VS")))
        environ = mock.patch.dict(msvc_env.os.environ, {
            "GITHUB_ENV": str(env_file), "GITHUB_PATH": str(path_file)})
        with fake_vswhere, run, installation, environ, \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            result = msvc_env.main(["--arch", "x64", "--toolset", toolset])
        read = lambda path: path.read_text() if path.exists() else ""
        return result, read(env_file), read(path_file), out.getvalue(), err.getvalue()

    def test_main_writes_the_environment_and_path_files(self):
        with tempfile.TemporaryDirectory() as root:
            fake = FakeCmd(BEFORE, AFTER)
            result, env, path, out, _ = self.run_main(root, fake)
        self.assertEqual(result, 0)
        self.assertEqual(env.splitlines(), [
            "INCLUDE=" + AFTER["INCLUDE"],
            "VCToolsVersion=14.52.35717",
            "WindowsSDKVersion=10.0.26100.0\\",
        ])
        self.assertEqual(path.splitlines(), [
            r"C:\Kits\10\bin\x64",
            r"C:\VS\VC\Tools\MSVC\14.52.35717\bin\HostX64\x64",
        ])
        self.assertIn("MSVC 14.52.35717 x64", out)
        self.assertIn("-vcvars_ver=14.52.35717", fake.commands[1])
        self.assertTrue(fake.commands[1].startswith('cmd.exe /d /u /s /c "call "'))

    def test_main_fails_without_writing_when_the_toolset_is_missing(self):
        with tempfile.TemporaryDirectory() as root:
            result, env, path, _, err = self.run_main(
                root, FakeCmd(BEFORE, AFTER), toolset="14.60")
        self.assertEqual(result, 1)
        self.assertEqual((env, path), ("", ""))
        self.assertIn("::error::MSVC toolset 14.60 is not installed; installed "
                      "toolsets: 14.52.35717", err)

    def test_main_fails_when_vcvarsall_reports_an_error(self):
        log = b"[ERROR:vcvars.bat] Toolset directory for version '14.52' was not found."
        with tempfile.TemporaryDirectory() as root:
            result, env, path, _, err = self.run_main(
                root, FakeCmd(BEFORE, AFTER, log=log))
        self.assertEqual(result, 1)
        self.assertEqual((env, path), ("", ""))
        self.assertIn("Toolset directory", err)

    def test_main_needs_the_github_files(self):
        err = io.StringIO()
        with mock.patch.dict(msvc_env.os.environ, {}, clear=True), \
                contextlib.redirect_stderr(err):
            self.assertEqual(msvc_env.main(["--toolset", "14.52"]), 2)

    def test_find_installation_reports_a_missing_vswhere(self):
        with self.assertRaisesRegex(msvc_env.MsvcEnvError, "vswhere.exe was not found"):
            msvc_env.find_installation(pathlib.Path("/nonexistent/vswhere.exe"))

    def test_find_installation_asks_for_the_x64_tools(self):
        with tempfile.TemporaryDirectory() as root:
            vswhere = pathlib.Path(root, "vswhere.exe")
            vswhere.write_text("")
            completed = subprocess.CompletedProcess([], 0, stdout="C:\\VS\r\n", stderr="")
            with mock.patch.object(msvc_env.subprocess, "run",
                                   return_value=completed) as run:
                self.assertEqual(msvc_env.find_installation(vswhere), "C:\\VS")
            arguments = run.call_args.args[0]
            self.assertIn(msvc_env.VC_TOOLS_COMPONENT, arguments)
            completed.stdout = ""
            with mock.patch.object(msvc_env.subprocess, "run",
                                   return_value=completed):
                with self.assertRaisesRegex(msvc_env.MsvcEnvError, "no Visual Studio"):
                    msvc_env.find_installation(vswhere)


if __name__ == "__main__":
    unittest.main()
