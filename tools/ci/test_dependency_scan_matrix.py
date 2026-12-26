import json
import pathlib
import re
import unittest

import yaml

import dependency_scan_matrix


ROOT = pathlib.Path(__file__).resolve().parents[2]

CI_CONFIGURATIONS = [
    ("linux-debug", "x64-linux", "x64-linux", {"desktop", "tests"}, "ci.yml", "id: linux-gcc"),
    ("linux-patent-free", "x64-linux", "x64-linux", {"desktop", "tests", "patent-free-ffmpeg"},
     "ci.yml", "LUX_FFMPEG_PATENT_DECODERS=OFF"),
    ("macos-debug", "arm64-osx", "arm64-osx", {"desktop", "tests"}, "ci.yml", "id: macos-xcode"),
    ("windows", "x64-windows-clang", "x64-windows", {"desktop", "tests"}, "ci.yml",
     "--x-feature=desktop --x-feature=tests"),
    ("windows-core", "x64-windows-clang", "x64-windows", {"tests"}, "ci.yml", "cmake --preset windows-debug"),
    ("asan-linux", "x64-linux-asan", "x64-linux", {"desktop", "tests"}, "ci.yml", "triplet: x64-linux-asan"),
    ("tsan-linux", "x64-linux-tsan", "x64-linux", {"desktop", "tests"}, "ci.yml", "triplet: x64-linux-tsan"),
    ("asan-macos", "arm64-osx-asan", "arm64-osx", {"desktop", "tests"}, "ci.yml", "triplet: arm64-osx-asan"),
    ("fuzz", "x64-linux-asan", "x64-linux", {"tests", "port-fuzz"}, "fuzz-continuous.yml",
     "cmake --preset fuzz"),
    ("web", "wasm32-emscripten", "x64-linux", {"tests"}, "web-conformance.yml", "wasm-release"),
    ("web-threaded", "wasm32-emscripten-threaded", "x64-linux", {"tests"}, "web-conformance.yml",
     "wasm-threaded"),
    ("apple-ios", "arm64-ios-lux", "arm64-osx", set(), "apple.yml", "apple-xcframework"),
    ("apple-ios-simulator", "arm64-ios-simulator-lux", "arm64-osx", set(), "apple.yml",
     "apple-xcframework"),
    ("apple-tvos", "arm64-tvos-lux", "arm64-osx", set(), "apple.yml", "apple-xcframework"),
    ("apple-tvos-simulator", "arm64-tvos-simulator-lux", "arm64-osx", set(), "apple.yml",
     "apple-xcframework"),
    ("apple-ios-port-tests", "arm64-ios-simulator-lux", "arm64-osx", {"tests"}, "apple.yml",
     "cmake --preset apple-ios-simulator-tests"),
    ("apple-tvos-port-tests", "arm64-tvos-simulator-lux", "arm64-osx", {"tests"}, "apple.yml",
     "cmake --preset apple-tvos-simulator-tests"),
]


def scanned_rows():
    rows = [row for matrix in dependency_scan_matrix.matrices(True) for row in matrix["include"]]
    rows.append({"id": "arm64-osx", "triplet": "arm64-osx", "host": "arm64-osx",
                 "features": "desktop tests"})
    return [dict(row, host=row.get("host", "x64-windows"), features=set(row["features"].split()))
            for row in rows]


def is_scanned(triplet, host, features, rows):
    return any(
        row["triplet"] == triplet and row["host"] == host and features <= row["features"]
        and ("patent-free-ffmpeg" in features) == ("patent-free-ffmpeg" in row["features"])
        for row in rows)


def preset_features(presets, name):
    variables = {}
    def collect(preset_name):
        preset = presets[preset_name]
        parents = preset.get("inherits", [])
        for parent in [parents] if isinstance(parents, str) else parents:
            collect(parent)
        variables.update(preset.get("cacheVariables", {}))
    collect(name)
    features = set()
    if variables.get("LUX_BUILD_TESTS"):
        features.add("tests")
        if variables.get("LUX_FUZZING"):
            features.add("port-fuzz")
    if variables.get("LUX_PORT", "desktop") == "desktop":
        features.add("desktop")
    return features


class DependencyScanMatrixTest(unittest.TestCase):
    def test_every_configuration_that_ci_builds_has_a_scanned_vcpkg_closure(self):
        rows = scanned_rows()
        for name, triplet, host, features, workflow, marker in CI_CONFIGURATIONS:
            with self.subTest(name=name):
                text = (ROOT / ".github/workflows" / workflow).read_text(encoding="utf-8")
                self.assertIn(marker, text)
                self.assertTrue(is_scanned(triplet, host, features, rows),
                                f"{name}: {triplet} with {sorted(features)} is not scanned")

    def test_the_scan_matrix_names_a_closure_for_each_ci_triplet_and_preset(self):
        listed = {row[1] for row in CI_CONFIGURATIONS}
        workflows = (ROOT / ".github/workflows").glob("*.yml")
        pattern = re.compile(r"(?:VCPKG_TARGET_TRIPLET=|triplet:\s*)([a-z0-9-]+)")
        for workflow in workflows:
            if workflow.name == "dependency-scan.yml":
                continue
            with self.subTest(workflow=workflow.name):
                found = set(pattern.findall(workflow.read_text(encoding="utf-8")))
                self.assertFalse(found - listed, f"triplets without a scan row: {found - listed}")
        presets = {preset["name"]: preset
                   for preset in json.loads((ROOT / "CMakePresets.json").read_text(
                       encoding="utf-8"))["configurePresets"]}
        built = [row[3] for row in CI_CONFIGURATIONS]
        for name in presets:
            with self.subTest(preset=name):
                self.assertTrue(any(preset_features(presets, name) <= features for features in built))

    def test_the_patent_free_desktop_closure_is_scanned_on_linux_and_macos(self):
        rows = {row["id"]: row for row in scanned_rows()}
        for identifier in ("x64-linux-patent-free", "x64-osx-patent-free"):
            self.assertIn("patent-free-ffmpeg", rows[identifier]["features"])
            self.assertIn("desktop", rows[identifier]["features"])

    def test_extended_matrix_adds_distinct_target_configurations(self):
        baseline = dependency_scan_matrix.matrices(False)
        extended = dependency_scan_matrix.matrices(True)
        base_rows = [row for matrix in baseline for row in matrix["include"]]
        all_rows = [row for matrix in extended for row in matrix["include"]]
        self.assertEqual(len({row["id"] for row in all_rows}), len(all_rows))
        self.assertTrue(all(row in all_rows for row in base_rows))
        by_id = {row["id"]: row for row in all_rows}
        self.assertEqual(by_id["arm64-linux"]["host"], "arm64-linux")
        self.assertIn("port-fuzz", by_id["x64-linux-asan-fuzz"]["features"].split())
        self.assertIn("patent-free-ffmpeg", by_id["x64-osx-patent-free"]["features"].split())
        self.assertEqual(by_id["x64-osx-patent-free"]["host"], "x64-osx")
        self.assertEqual(by_id["x64-osx-patent-free"]["runner"], "macos-26-intel")
        self.assertIn("desktop", by_id["x64-windows-clang-desktop"]["features"].split())
        self.assertTrue(by_id["x64-linux-tsan"]["clang"])
        self.assertTrue(by_id["x64-linux-asan-fuzz"]["clang"])

    def test_all_repo_triplets_have_a_selected_configuration(self):
        root = pathlib.Path(__file__).resolve().parents[2]
        files = list((root / "cmake/triplets").glob("*.cmake"))
        triplets = {path.stem for path in files}
        layers = {stem for stem in triplets
                  if any(f"/{stem}.cmake" in path.read_text(encoding="utf-8")
                         for path in files if path.stem != stem)}
        triplets -= layers
        matrices = dependency_scan_matrix.matrices(True)
        selected = {row["triplet"] for matrix in matrices for row in matrix["include"]}
        selected.add("arm64-osx")
        self.assertFalse(triplets - selected, f"unselected triplets: {triplets - selected}")
        self.assertIn("wasm32-emscripten", selected)

    def test_daily_matrix_omits_expensive_extended_jobs(self):
        daily = dependency_scan_matrix.matrices(False)
        expanded = dependency_scan_matrix.matrices(True)
        self.assertEqual(sum(len(matrix["include"]) for matrix in daily), 8)
        self.assertGreater(sum(len(matrix["include"]) for matrix in expanded), 8)

    def test_windows_scan_uses_the_llvm_pin_of_the_engine_job(self):
        workflows = pathlib.Path(__file__).resolve().parents[2] / ".github/workflows"
        scan = yaml.load((workflows / "dependency-scan.yml").read_text(encoding="utf-8"),
                         Loader=yaml.BaseLoader)
        ci = yaml.load((workflows / "ci.yml").read_text(encoding="utf-8"),
                       Loader=yaml.BaseLoader)
        scan_env = scan["jobs"]["windows-dependencies"]["env"]
        ci_env = ci["jobs"]["windows"]["env"]
        for key in ("LLVM_VERSION", "LLVM_SHA256"):
            self.assertEqual(scan_env[key], ci_env[key])
        self.assertRegex(scan_env["LLVM_SHA256"], r"\A[0-9a-f]{64}\Z")

    def test_windows_scan_loads_the_msvc_toolset_of_the_engine_job(self):
        workflows = pathlib.Path(__file__).resolve().parents[2] / ".github/workflows"

        def msvc_steps(name, job):
            workflow = yaml.load((workflows / name).read_text(encoding="utf-8"),
                                 Loader=yaml.BaseLoader)
            return [step["run"] for step in workflow["jobs"][job]["steps"]
                    if "msvc_env.py" in step.get("run", "")]

        self.assertEqual(msvc_steps("dependency-scan.yml", "windows-dependencies"),
                         msvc_steps("ci.yml", "windows"))
        for path in workflows.glob("*.yml"):
            self.assertNotIn("ilammy/msvc-dev-cmd", path.read_text(encoding="utf-8"),
                             path.name)


if __name__ == "__main__":
    unittest.main()
