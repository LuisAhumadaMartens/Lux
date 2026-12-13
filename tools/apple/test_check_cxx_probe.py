import contextlib
import io
import json
import pathlib
import tempfile
import unittest

import check_cxx_probe


def document(system, deployment, print_result="supported", float_result="supported"):
    return {
        "target_system": system,
        "deployment_target": deployment,
        "apple_toolchain": "Xcode",
        "apple_toolchain_version": "26.6",
        "standard_library": "libc++",
        "standard_library_version": "210108",
        "mode": "compile-link",
        "features": [
            {"probe": "print", "feature": "x", "status": "pending", "result": print_result},
            {"probe": "format_floating_point", "feature": "y", "status": "pending",
             "result": float_result},
            {"probe": "stacktrace", "feature": "z", "status": "banned", "result": "unsupported"},
        ],
    }


def run(documents):
    with tempfile.TemporaryDirectory() as directory:
        paths = []
        for index, data in enumerate(documents):
            path = pathlib.Path(directory) / f"{index}.json"
            path.write_text(json.dumps(data), encoding="utf-8")
            paths.append(str(path))
        out = io.StringIO()
        err = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = check_cxx_probe.main(paths)
        return code, out.getvalue(), err.getvalue()


def passing():
    return [document("iOS", "17.0"), document("tvOS", "17.0"), document("Darwin", "14.0")]


class CheckCxxProbeTest(unittest.TestCase):
    def test_floors_match_the_compatibility_matrix(self):
        compatibility = (
            pathlib.Path(__file__).resolve().parents[2] / "docs/compatibility.md"
        ).read_text(encoding="utf-8")
        self.assertIn("| iOS, iPadOS, tvOS | 17 |", compatibility)
        self.assertIn("| macOS | 14 |", compatibility)
        self.assertEqual(check_cxx_probe.FLOORS, {"iOS": 17, "tvOS": 17, "Darwin": 14})

    def test_passing_results_exit_zero_and_print_a_table(self):
        code, out, err = run(passing())
        self.assertEqual(code, 0)
        self.assertEqual(err, "")
        self.assertIn("| macOS 14.0 | Xcode 26.6, libc++ 210108 | compile-link | supported | supported |", out)

    def test_an_unsupported_required_feature_fails(self):
        documents = passing()
        documents[0] = document("iOS", "17.0", print_result="unsupported")
        code, _, err = run(documents)
        self.assertEqual(code, 1)
        self.assertIn("print is unsupported for iOS 17.0.", err)

    def test_a_target_above_the_floor_fails(self):
        documents = passing()
        documents[2] = document("Darwin", "15.0")
        code, _, err = run(documents)
        self.assertEqual(code, 1)
        self.assertIn("macOS was probed at 15.0, not at the floor 14.", err)

    def test_a_missing_platform_fails(self):
        code, _, err = run(passing()[:2])
        self.assertEqual(code, 1)
        self.assertIn("No result for macOS.", err)

    def test_a_missing_probe_is_reported(self):
        data = document("iOS", "17.0")
        data["features"] = data["features"][:1]
        self.assertEqual(
            check_cxx_probe.check(data),
            ["format_floating_point is missing for iOS 17.0."])

    def test_an_unknown_system_is_rejected(self):
        self.assertEqual(
            check_cxx_probe.check(document("Linux", "6.0")),
            ["Unknown target system 'Linux'."])


if __name__ == "__main__":
    unittest.main()
