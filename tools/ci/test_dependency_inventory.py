import contextlib
import io
import json
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

import dependency_inventory


REPOSITORY_POLICY = pathlib.Path(__file__).parent / "dependency_tools.json"


class DependencyInventoryTest(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(self.directory.cleanup)
        self.root = pathlib.Path(self.directory.name)
        self.workflows = self.root / "workflows"
        self.workflows.mkdir()
        self.workflow = self.workflows / "ci.yml"
        self.workflow.write_text(
            "jobs:\n  build:\n    env:\n      TOOL_VERSION: '1.2.3'\n"
            "    steps:\n      - uses: example/action/sub@" + "a" * 40 + "\n",
            encoding="utf-8"
        )
        self.emsdk = self.root / "emsdk-version.txt"
        self.emsdk.write_text("6.0.13\n", encoding="utf-8")
        self.swift = self.root / "swift.json"
        self.swift.write_text('{"name": "consumer", "dependencies": []}', encoding="utf-8")

    def test_inventory_exposes_unscanned_scope(self):
        inventory = dependency_inventory.make_inventory(self.workflows, self.emsdk, self.swift, None)
        self.assertIn({"gap": "vcpkg-closures", "issue": None,
                       "scope": "vcpkg dependency closures and advisory matching for every host and target triplet"},
                      inventory["unscanned"])
        self.assertNotIn("tool-advisories", {gap["gap"] for gap in inventory["unscanned"]})
        self.assertEqual(inventory["actions"][0]["source"],
                         "https://github.com/example/action/tree/" + "a" * 40 + "/sub")
        self.assertEqual(inventory["tools"][0]["version"], "1.2.3")
        self.assertEqual(inventory["swift_dependencies"], [])
        self.assertEqual(inventory["swift_package_name"], "consumer")
        self.assertNotIn("licences-sbom", {gap["gap"] for gap in inventory["unscanned"]})
        self.swift.write_text('{"dependencies": [{"sourceControl": {}}]}', encoding="utf-8")
        inventory = dependency_inventory.make_inventory(self.workflows, self.emsdk, self.swift, None)
        self.assertIn({"gap": "swift-dependencies", "issue": None,
                       "scope": "Swift external dependencies and advisory matching"}, inventory["unscanned"])

    def test_known_gaps_carry_their_issue(self):
        known = {"vcpkg-closures": 11, "action-advisories": 12}
        inventory = dependency_inventory.make_inventory(self.workflows, self.emsdk, self.swift, None,
                                                        known_gaps=known)
        self.assertEqual({gap["gap"]: gap["issue"] for gap in inventory["unscanned"]}, known)

    def test_a_known_gap_that_is_no_longer_reported_is_rejected(self):
        for gap in ("swift-dependencies", "tool-advisories"):
            with self.subTest(gap=gap), self.assertRaisesRegex(ValueError, gap + r" \(#7\)"):
                dependency_inventory.make_inventory(self.workflows, self.emsdk, self.swift, None,
                                                    known_gaps={gap: 7})

    def test_known_gaps_file_is_validated(self):
        path = self.root / "gaps.json"
        for text in ('{}', '[{"gap": "vcpkg-closures"}]', '[{"gap": "Bad Name", "issue": 1}]',
                     '[{"gap": "vcpkg-closures", "issue": 0}]', '[{"gap": "vcpkg-closures", "issue": true}]',
                     '[{"gap": "vcpkg-closures", "issue": 1}, {"gap": "vcpkg-closures", "issue": 2}]',
                     '[{"gap": "vcpkg-closures", "issue": 1, "note": "x"}]'):
            with self.subTest(text=text):
                path.write_text(text, encoding="utf-8")
                with self.assertRaises(ValueError):
                    dependency_inventory.load_known_gaps(path)
        path.write_text('[{"gap": "vcpkg-closures", "issue": 1566}]', encoding="utf-8")
        self.assertEqual(dependency_inventory.load_known_gaps(path), {"vcpkg-closures": 1566})

    def fixture_policy(self, extra=()):
        real = json.loads(REPOSITORY_POLICY.read_text(encoding="utf-8"))
        kept = [entry for entry in real if entry["tool"] in ("doxygen", "nodejs", "emsdk")]
        kept.append({"tool": "TOOL_VERSION", "advisories": {"none": "A fixture tool without advisories."},
                     "provenance": {"none": "A fixture tool without a download."}})
        path = self.root / "tools.json"
        path.write_text(json.dumps(kept + list(extra)), encoding="utf-8")
        return path

    def run_main(self, known):
        gaps = self.root / "gaps.json"
        gaps.write_text(json.dumps([{"gap": gap, "issue": issue} for gap, issue in known.items()]),
                        encoding="utf-8")
        argv = ["dependency_inventory.py"]
        for option, path in (("--workflows", self.workflows), ("--emsdk", self.emsdk), ("--swift", self.swift),
                             ("--output", self.root / "inventory.json"), ("--known-gaps", gaps),
                             ("--tool-policy", self.fixture_policy())):
            argv += [option, str(path.resolve())]
        stdout, stderr = io.StringIO(), io.StringIO()
        with mock.patch.object(sys, "argv", argv), contextlib.chdir(pathlib.Path(__file__).parents[2]), \
                contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            status = dependency_inventory.main()
        return status, stdout.getvalue(), stderr.getvalue()

    def test_tracked_gaps_warn_and_untracked_gaps_fail(self):
        tracked = {"vcpkg-closures": 11, "action-advisories": 12}
        status, stdout, stderr = self.run_main(tracked)
        self.assertEqual(status, 0, stderr)
        self.assertEqual(stdout.count("::warning title=Dependency scan coverage::unscanned: "), 2)
        self.assertIn("(tracked by #12)", stdout)
        self.assertEqual(stderr, "")
        del tracked["action-advisories"]
        status, stdout, stderr = self.run_main(tracked)
        self.assertEqual(status, 1)
        self.assertEqual(stdout.count("::warning"), 1)
        self.assertIn("unscanned: GitHub Actions advisory matching for pinned commits", stderr)
        self.assertIn("(no tracking issue)", stderr)

    def test_tools_without_an_advisory_source_or_download_are_named_with_their_reason(self):
        status, stdout, stderr = self.run_main({"vcpkg-closures": 11, "action-advisories": 12})
        self.assertEqual(status, 0, stderr)
        self.assertIn("::notice title=Dependency scan coverage::TOOL_VERSION has no advisory source: "
                      "A fixture tool without advisories.", stdout)
        self.assertIn("::notice title=Dependency scan coverage::TOOL_VERSION has no verified download: "
                      "A fixture tool without a download.", stdout)
        self.assertIn("nodejs has no verified download", stdout)

    def test_the_repository_tracks_every_current_gap(self):
        known = dependency_inventory.load_known_gaps(
            pathlib.Path(__file__).parent / "dependency_coverage_gaps.json")
        self.assertEqual(set(known), {"vcpkg-closures", "action-advisories"})

    def test_unpinned_actions_are_rejected(self):
        self.workflow.write_text("jobs:\n  build:\n    steps:\n      - uses: example/action@main\n",
                                 encoding="utf-8")
        with self.assertRaises(ValueError):
            dependency_inventory.workflow_inventory(self.workflows)

    def test_pinned_tool_files_require_literal_versions(self):
        doxygen = self.root / "tools/cpp-reference/doxygen.py"
        node = self.root / "tools/site/.nvmrc"
        doxygen.parent.mkdir(parents=True)
        node.parent.mkdir(parents=True)
        doxygen.write_text('VERSION = "1.18.0"\n', encoding="utf-8")
        node.write_text("26.13.0\n", encoding="utf-8")
        tools = dependency_inventory.pinned_tool_inventory(self.root)
        self.assertEqual([(t["name"], t["version"]) for t in tools],
                         [("doxygen", "1.18.0"), ("nodejs", "26.13.0")])
        doxygen.write_text("VERSION = get_version()\n", encoding="utf-8")
        with self.assertRaises(ValueError):
            dependency_inventory.pinned_tool_inventory(self.root)
        doxygen.write_text('VERSION = "1.18.0"\n', encoding="utf-8")
        node.write_text("latest\n", encoding="utf-8")
        with self.assertRaises(ValueError):
            dependency_inventory.pinned_tool_inventory(self.root)

    def test_setup_action_versions_are_inventoried(self):
        self.workflow.write_text(
            "jobs:\n  build:\n    steps:\n"
            "      - uses: actions/setup-node@" + "a" * 40 + "\n"
            "        with:\n          node-version: 24.22.2\n"
            "      - uses: actions/setup-java@" + "b" * 40 + "\n"
            "        with:\n          java-version: 21.0.13+9\n"
            "      - env:\n          EMSDK_MANAGER_COMMIT: " + "c" * 40 + "\n",
            encoding="utf-8"
        )
        _, tools = dependency_inventory.workflow_inventory(self.workflows)
        self.assertEqual([(t["name"], t["version"]) for t in tools],
                         [("node-version", "24.22.2"), ("java-version", "21.0.13+9"),
                          ("EMSDK_MANAGER_COMMIT", "c" * 40)])

    def test_custom_scan_uses_exact_versions_and_deduplicates_actions(self):
        inventory = {
            "actions": [
                {"name": "actions/cache/save", "version": "a" * 40},
                {"name": "actions/cache/restore", "version": "a" * 40}
            ],
            "tools": [
                {"name": "TYPOS_VERSION", "version": "1.0.0"},
                {"name": "LYCHEE_VERSION", "version": "2.0.0"},
                {"name": "VALE_VERSION", "version": "3.0.0"},
                {"name": "PNPM_VERSION", "version": "4.0.0"},
                {"name": "OSV_VERSION", "version": "5.0.0"},
                {"name": "ACTIONLINT_VERSION", "version": "6.0.0"},
                {"name": "KOTLIN_VERSION", "version": "7.0.0"},
                {"name": "EMSDK_MANAGER_COMMIT", "version": "b" * 40}
            ]
        }
        policy = dependency_inventory.load_tool_policy(REPOSITORY_POLICY)
        entries = dependency_inventory.custom_scan_input(inventory, policy)["results"][0]["packages"]
        self.assertEqual(len(entries), 10)
        self.assertIn({"package": {"name": "org.jetbrains.kotlin:kotlin-compiler",
                                   "ecosystem": "Maven", "version": "7.0.0"}}, entries)
        self.assertIn({"package": {"name": "org.jetbrains.kotlin:kotlin-stdlib",
                                   "ecosystem": "Maven", "version": "7.0.0"}}, entries)
        self.assertIn({"package": {"name": "github.com/actions/cache", "commit": "a" * 40}}, entries)
        self.assertIn({"package": {"name": "github.com/emscripten-core/emsdk",
                                   "commit": "b" * 40}}, entries)
        self.assertIn({"package": {"name": "github.com/errata-ai/vale",
                                   "ecosystem": "Go", "version": "v3.0.0"}}, entries)
        self.assertIn({"package": {"name": "pnpm", "ecosystem": "npm", "version": "4.0.0"}}, entries)
        self.assertIn({"package": {"name": "github.com/google/osv-scanner",
                                   "ecosystem": "Go", "version": "v5.0.0"}}, entries)
        self.assertIn({"package": {"name": "github.com/rhysd/actionlint",
                                   "ecosystem": "Go", "version": "v6.0.0"}}, entries)
        inventory["tools"] = [t for t in inventory["tools"] if t["name"] != "VALE_VERSION"]
        with self.assertRaises(ValueError):
            dependency_inventory.custom_scan_input(inventory, policy)

    def test_tool_policy_file_is_validated(self):
        path = self.root / "policy.json"
        valid = {"tool": "A_VERSION", "advisories": {"none": "No advisory source exists."},
                 "provenance": {"sha256": ["A_SHA256"]}}
        bad = [
            {}, [[]], [{**valid, "extra": 1}], [{**valid, "tool": "bad name"}], [valid, valid],
            [{**valid, "advisories": {"none": "short"}}],
            [{**valid, "advisories": {"none": "A reason that is long enough.", "osv": []}}],
            [{**valid, "advisories": {"osv": []}}],
            [{**valid, "advisories": {"osv": [{"name": "x"}]}}],
            [{**valid, "advisories": {"osv": [{"name": "x", "commit": False}]}}],
            [{**valid, "advisories": {"osv": [{"name": "x", "ecosystem": "", "prefix": ""}]}}],
            [{**valid, "provenance": {"sha256": []}}], [{**valid, "provenance": {"sha256": [1]}}],
            [{**valid, "provenance": {"none": "x"}}], [{**valid, "provenance": {}}],
        ]
        for entries in bad:
            with self.subTest(entries=entries):
                path.write_text(json.dumps(entries), encoding="utf-8")
                with self.assertRaises(ValueError):
                    dependency_inventory.load_tool_policy(path)
        path.write_text(json.dumps([valid]), encoding="utf-8")
        self.assertEqual(set(dependency_inventory.load_tool_policy(path)), {"A_VERSION"})

    def test_tool_policy_must_match_the_pinned_tools_and_their_digests(self):
        digest = "d" * 64
        tool = {"name": "A_VERSION", "version": "1.0.0", "source": "ci.yml",
                "digests": {"A_SHA256_LINUX": digest, "A_SHA256_MAC": digest}}
        policy = {"A_VERSION": {"advisories": {"none": "No advisory source exists."},
                                "provenance": {"sha256": ["A_SHA256"]}}}
        self.assertEqual(dependency_inventory.apply_tool_policy([tool], policy),
                         [{"tool": "A_VERSION", "kind": "advisories",
                           "reason": "No advisory source exists."}])
        with self.assertRaisesRegex(ValueError, "without a tool policy: A_VERSION"):
            dependency_inventory.apply_tool_policy([tool], {})
        with self.assertRaisesRegex(ValueError, "no longer pinned: B_VERSION"):
            dependency_inventory.apply_tool_policy(
                [tool], {**policy, "B_VERSION": policy["A_VERSION"]})
        for digests in ({}, {"A_SHA256": "nothex"}, {"A_SHA256": digest, "A_SHA256_X": digest.upper()},
                        {"OTHER_SHA256": digest}):
            with self.subTest(digests=digests), self.assertRaisesRegex(ValueError, "lacks a valid SHA-256"):
                dependency_inventory.apply_tool_policy([{**tool, "digests": digests}], policy)

    def test_workflow_tools_record_the_digests_beside_their_version(self):
        self.workflow.write_text(
            "jobs:\n  build:\n    env:\n      TOOL_VERSION: '1.2.3'\n      TOOL_SHA256: " + "e" * 64
            + "\n      TOOL_SHA256_ARM: " + "f" * 64 + "\n      OTHER: x\n"
            "    steps:\n      - uses: example/action@" + "a" * 40 + "\n", encoding="utf-8")
        _, tools = dependency_inventory.workflow_inventory(self.workflows)
        self.assertEqual(tools[0]["digests"], {"TOOL_SHA256": "e" * 64, "TOOL_SHA256_ARM": "f" * 64})

    def test_doxygen_digests_come_from_the_archive_table(self):
        doxygen = self.root / "tools/cpp-reference/doxygen.py"
        node = self.root / "tools/site/.nvmrc"
        doxygen.parent.mkdir(parents=True)
        node.parent.mkdir(parents=True)
        node.write_text("26.13.0\n", encoding="utf-8")
        doxygen.write_text(
            'VERSION = "1.18.0"\nARCHIVES = {("Linux", "x86_64"): (f"{VERSION}.tgz", "' + "a" * 64
            + '", "bin")}\n', encoding="utf-8")
        tools = dependency_inventory.pinned_tool_inventory(self.root)
        self.assertEqual(tools[0]["digests"], {"Linux-x86_64": "a" * 64})
        doxygen.write_text('VERSION = "1.18.0"\nARCHIVES = {"Linux": "x"}\n', encoding="utf-8")
        with self.assertRaises(ValueError):
            dependency_inventory.pinned_tool_inventory(self.root)

    def test_the_repository_policy_covers_every_pinned_tool(self):
        root = pathlib.Path(__file__).parents[2]
        policy = dependency_inventory.load_tool_policy(REPOSITORY_POLICY)
        inventory = dependency_inventory.make_inventory(
            root / ".github/workflows", root / "cmake/emsdk-version.txt", self.swift, None, root,
            tool_policy=policy)
        self.assertEqual({tool["name"] for tool in inventory["tools"]}, set(policy))
        named = {(entry["tool"], entry["kind"]) for entry in inventory["tool_exceptions"]}
        self.assertIn(("nodejs", "provenance"), named)
        self.assertNotIn(("KOTLIN_VERSION", "advisories"), named)
        self.assertNotIn(("KOTLIN_VERSION", "provenance"), named)

    def test_installed_ports_include_host_target_and_spdx_licences(self):
        installed = self.root / "installed"
        status = installed / "vcpkg" / "status"
        status.parent.mkdir(parents=True)
        status.write_text(
            "Package: example\nVersion: 1.0\nArchitecture: x64-linux\nStatus: install ok installed\n\n"
            "Package: example\nFeature: feature\nArchitecture: x64-linux\nStatus: install ok installed\n\n"
            "Package: other\nVersion: 2.0\nPort-Version: 1\nArchitecture: arm64-ios-lux\n"
            "Status: install ok installed\n", encoding="utf-8"
        )
        for triplet, name, version in (
                ("x64-linux", "example", "1.0"), ("arm64-ios-lux", "other", "2.0#1")):
            path = installed / triplet / "share" / name / "vcpkg.spdx.json"
            path.parent.mkdir(parents=True)
            path.write_text(json.dumps({
                "spdxVersion": "SPDX-2.3",
                "packages": [{"name": name, "SPDXID": "SPDXRef-port",
                              "versionInfo": version, "licenseConcluded": "MIT",
                              "homepage": "https://example.org"}]
            }), encoding="utf-8")
        ports = dependency_inventory.installed_inventory(installed)
        self.assertEqual({p["triplet"] for p in ports}, {"x64-linux", "arm64-ios-lux"})
        self.assertTrue(all(p["license"] == "MIT" for p in ports))
        self.assertEqual(next(p for p in ports if p["name"] == "example")["features"],
                         ["core", "feature"])
        path.unlink()
        with self.assertRaises((ValueError, dependency_inventory.third_party.InventoryError)):
            dependency_inventory.installed_inventory(installed)

    def test_missing_and_invalid_swift_dump_fails(self):
        self.swift.write_text('{"dependencies": null}', encoding="utf-8")
        with self.assertRaises(ValueError):
            dependency_inventory.make_inventory(self.workflows, self.emsdk, self.swift, None)


if __name__ == "__main__":
    unittest.main()
