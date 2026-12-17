import contextlib
import io
import json
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

import dependency_sbom


def lockfile_sbom():
    return {
        "bomFormat": "CycloneDX",
        "specVersion": "1.6",
        "version": 1,
        "components": [
            {"type": "library", "name": "left-pad", "version": "1.3.0",
             "purl": "pkg:npm/left-pad@1.3.0", "licenses": [{"license": {"name": "MIT"}}]},
            {"type": "library", "name": "yaml", "version": "6.0.3",
             "purl": "pkg:pypi/yaml@6.0.3", "licenses": [{"license": {"name": "MIT"}}]},
        ],
    }


def coverage_inventory():
    return {
        "actions": [
            {"name": "actions/checkout", "version": "a" * 40, "license": "NOASSERTION",
             "source": "https://github.com/actions/checkout/tree/" + "a" * 40,
             "used_by": [".github/workflows/ci.yml:10", ".github/workflows/ci.yml:20"]},
            {"name": "owner/repo/sub/path", "version": "b" * 40, "license": "NOASSERTION",
             "source": "https://github.com/owner/repo/tree/" + "b" * 40 + "/sub/path",
             "used_by": [".github/workflows/ci.yml:30"]},
        ],
        "tools": [
            {"name": "TYPOS_VERSION", "version": "1.2.3", "source": ".github/workflows/a.yml",
             "license": "NOASSERTION"},
            {"name": "TYPOS_VERSION", "version": "1.2.3", "source": ".github/workflows/b.yml",
             "license": "NOASSERTION"},
            {"name": "emsdk", "version": "5.0.0", "source": "cmake/emsdk-version.txt",
             "license": "NOASSERTION"},
        ],
        "swift_package_name": "consumer",
        "swift_dependencies": [],
    }


def native_ports(triplet, licence="MIT"):
    return [
        {"name": "zlib", "version": "1.3.1", "triplet": triplet, "source": "https://zlib.net",
         "license": licence, "features": ["core"], "spdx": "x"},
        {"name": "ffmpeg", "version": "7.1#2", "triplet": triplet,
         "source": "https://ffmpeg.org", "license": "LGPL-2.1-or-later AND GPL-2.0-only",
         "features": ["core", "avcodec"], "spdx": "y"},
    ]


class DependencySbomTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(self.directory.cleanup)
        self.root = pathlib.Path(self.directory.name)

    def inventory(self, name, ports):
        path = self.root / name / "inventory.json"
        path.parent.mkdir(exist_ok=True)
        path.write_text(json.dumps(ports), encoding="utf-8")
        return path

    def build(self, sbom=None, coverage=None, inventories=None, problems=None):
        if inventories is None:
            inventories = [self.inventory("dependency-native-arm64-osx", native_ports("arm64-osx"))]
        problems = [] if problems is None else problems
        result = dependency_sbom.build_sbom(
            sbom or lockfile_sbom(), coverage or coverage_inventory(), inventories, "v1", problems)
        return result, problems

    def by_ref(self, sbom):
        return {item["bom-ref"]: item for item in sbom["components"]}

    def test_every_source_is_joined_into_one_bom(self):
        sbom, problems = self.build()
        self.assertEqual(problems, [])
        refs = self.by_ref(sbom)
        self.assertIn("pkg:npm/left-pad@1.3.0", refs)
        self.assertIn("pkg:pypi/yaml@6.0.3", refs)
        self.assertIn("pkg:github/actions/checkout@" + "a" * 40, refs)
        self.assertIn("pkg:github/owner/repo@" + "b" * 40 + "#sub/path", refs)
        self.assertIn("pkg:generic/TYPOS_VERSION@1.2.3", refs)
        self.assertIn("pkg:generic/emsdk@5.0.0", refs)
        self.assertIn("swift-package:consumer", refs)
        self.assertIn("pkg:generic/zlib@1.3.1?vcpkg_triplet=arm64-osx", refs)
        self.assertEqual(sbom["metadata"]["component"]["version"], "v1")
        self.assertEqual(len(refs), len(sbom["components"]))

    def test_the_root_depends_on_every_component(self):
        sbom, _ = self.build()
        graph = sbom["dependencies"]
        self.assertEqual(len(graph), 1)
        self.assertEqual(graph[0]["ref"], "lux")
        self.assertEqual(graph[0]["dependsOn"], [item["bom-ref"] for item in sbom["components"]])
        self.assertEqual(graph[0]["dependsOn"], sorted(graph[0]["dependsOn"]))

    def test_vcpkg_ports_keep_their_licence_expression_and_triplet(self):
        sbom, _ = self.build()
        ffmpeg = self.by_ref(sbom)["pkg:generic/ffmpeg@7.1%232?vcpkg_triplet=arm64-osx"]
        self.assertEqual(ffmpeg["licenses"],
                         [{"expression": "LGPL-2.1-or-later AND GPL-2.0-only"}])
        properties = {(item["name"], item["value"]) for item in ffmpeg["properties"]}
        self.assertIn(("lux:vcpkg-triplet", "arm64-osx"), properties)
        self.assertIn(("lux:vcpkg-feature", "avcodec"), properties)
        self.assertIn(("lux:inventory", "dependency-native-arm64-osx"), properties)

    def test_triplets_are_distinct_components_and_a_repeated_triplet_merges(self):
        inventories = [
            self.inventory("dependency-native-arm64-osx", native_ports("arm64-osx")),
            self.inventory("dependency-cross-arm64-osx-extra", native_ports("arm64-osx")),
            self.inventory("dependency-cross-x64-linux", native_ports("x64-linux")),
        ]
        sbom, problems = self.build(inventories=inventories)
        self.assertEqual(problems, [])
        zlib = [item for item in sbom["components"] if item["name"] == "zlib"]
        self.assertEqual(len(zlib), 2)
        merged = self.by_ref(sbom)["pkg:generic/zlib@1.3.1?vcpkg_triplet=arm64-osx"]
        inventory_names = {item["value"] for item in merged["properties"]
                           if item["name"] == "lux:inventory"}
        self.assertEqual(inventory_names,
                         {"dependency-native-arm64-osx", "dependency-cross-arm64-osx-extra"})
        scope = {item["value"] for item in sbom["metadata"]["properties"]
                 if item["name"] == "lux:vcpkg-inventory"}
        self.assertEqual(scope, {"dependency-native-arm64-osx", "dependency-cross-arm64-osx-extra",
                                 "dependency-cross-x64-linux"})

    def test_conflicting_licences_for_one_port_are_reported(self):
        inventories = [
            self.inventory("dependency-native-a", native_ports("arm64-osx", "MIT")),
            self.inventory("dependency-native-b", native_ports("arm64-osx", "Apache-2.0")),
        ]
        _, problems = self.build(inventories=inventories)
        self.assertEqual(len(problems), 1)
        self.assertTrue(all(item.startswith("conflicting licences") for item in problems))

    def test_unlicensed_lockfile_packages_are_reported(self):
        sbom = lockfile_sbom()
        del sbom["components"][0]["licenses"]
        _, problems = self.build(sbom=sbom)
        self.assertEqual(problems, ["lockfile package without a licence: pkg:npm/left-pad@1.3.0"])

    def test_duplicate_references_are_reported(self):
        sbom = lockfile_sbom()
        sbom["components"].append(dict(sbom["components"][0]))
        _, problems = self.build(sbom=sbom)
        self.assertEqual(problems, ["duplicate component reference: pkg:npm/left-pad@1.3.0"])

    def test_swift_external_dependencies_are_reported_not_hidden(self):
        coverage = coverage_inventory()
        coverage["swift_dependencies"] = [{"sourceControl": {}}]
        _, problems = self.build(coverage=coverage)
        self.assertEqual(problems, ["1 Swift external dependencies are not inventoried"])

    def test_missing_inputs_fail_loudly(self):
        with self.assertRaisesRegex(dependency_sbom.SbomError, "no vcpkg closure"):
            self.build(inventories=[])
        coverage = coverage_inventory()
        del coverage["swift_package_name"]
        with self.assertRaisesRegex(dependency_sbom.SbomError, "Swift package name"):
            self.build(coverage=coverage)
        coverage = coverage_inventory()
        coverage["actions"] = []
        with self.assertRaisesRegex(dependency_sbom.SbomError, "no actions"):
            self.build(coverage=coverage)
        with self.assertRaisesRegex(dependency_sbom.SbomError, "not CycloneDX"):
            self.build(sbom={"bomFormat": "SPDX"})
        with self.assertRaisesRegex(dependency_sbom.SbomError, "no components"):
            self.build(sbom={"bomFormat": "CycloneDX", "components": []})
        empty = self.inventory("dependency-native-empty", [])
        with self.assertRaisesRegex(dependency_sbom.SbomError, "lists no installed"):
            self.build(inventories=[empty])
        incomplete = self.inventory("dependency-native-incomplete", [{"name": "zlib"}])
        with self.assertRaisesRegex(dependency_sbom.SbomError, "without a version"):
            self.build(inventories=[incomplete])

    def test_output_is_deterministic_regardless_of_input_order(self):
        first = self.inventory("dependency-native-a", native_ports("arm64-osx"))
        second = self.inventory("dependency-cross-b", native_ports("x64-linux"))
        forward, _ = self.build(inventories=[first, second])
        backward, _ = self.build(inventories=[second, first])
        self.assertEqual(json.dumps(forward), json.dumps(backward))

    def run_main(self, sbom, coverage, inventories):
        paths = {}
        for name, content in (("lock.cdx.json", sbom), ("coverage.json", coverage)):
            paths[name] = self.root / name
            paths[name].write_text(json.dumps(content), encoding="utf-8")
        output = self.root / "out" / "project.cdx.json"
        argv = ["dependency_sbom.py", "--lockfile-sbom", str(paths["lock.cdx.json"]),
                "--coverage-inventory", str(paths["coverage.json"]), "--output", str(output),
                "--version", "abc123"]
        for inventory in inventories:
            argv += ["--native-inventory", str(inventory)]
        stderr = io.StringIO()
        with mock.patch.object(sys, "argv", argv), contextlib.redirect_stderr(stderr):
            status = dependency_sbom.main()
        return status, stderr.getvalue(), output

    def test_main_writes_the_bom_and_gates_on_completeness(self):
        inventory = self.inventory("dependency-native-arm64-osx", native_ports("arm64-osx"))
        status, stderr, output = self.run_main(lockfile_sbom(), coverage_inventory(), [inventory])
        self.assertEqual(status, 0, stderr)
        written = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(written["metadata"]["component"]["version"], "abc123")
        unlicensed = lockfile_sbom()
        del unlicensed["components"][1]["licenses"]
        status, stderr, output = self.run_main(unlicensed, coverage_inventory(), [inventory])
        self.assertEqual(status, 1)
        self.assertIn("project SBOM incomplete: lockfile package without a licence", stderr)
        self.assertTrue(output.exists())

    def test_main_reports_unreadable_inputs(self):
        status, stderr, output = self.run_main(
            lockfile_sbom(), coverage_inventory(), [self.root / "missing" / "inventory.json"])
        self.assertEqual(status, 2)
        self.assertIn("project SBOM failed: cannot read", stderr)
        self.assertFalse(output.exists())

    def test_noassertion_ports_keep_an_explicit_marker(self):
        inventory = self.inventory("dependency-native-arm64-osx",
                                   native_ports("arm64-osx", "NOASSERTION"))
        sbom, _ = self.build(inventories=[inventory])
        zlib = self.by_ref(sbom)["pkg:generic/zlib@1.3.1?vcpkg_triplet=arm64-osx"]
        self.assertEqual(zlib["licenses"], [{"license": {"name": "NOASSERTION"}}])


if __name__ == "__main__":
    unittest.main()
