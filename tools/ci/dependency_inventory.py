import argparse
import ast
import json
import pathlib
import re
import sys

import yaml

import check_action_pins
import third_party


VERSION_KEY = re.compile(r"^[A-Z][A-Z0-9_]*_VERSION$")
TRIPLET = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_.-]*$")
SHA256 = re.compile(r"[0-9a-f]{64}")
COMMIT = re.compile(r"[0-9a-f]{40}")
TOOL_KEY = re.compile(r"[A-Za-z][A-Za-z0-9_-]*")
DIGEST_KEY = re.compile(r"[A-Za-z][A-Za-z0-9_.-]*")


def yaml_version_entries(node):
    if isinstance(node, yaml.MappingNode):
        siblings = {
            key.value: value.value for key, value in node.value
            if isinstance(key, yaml.ScalarNode) and isinstance(value, yaml.ScalarNode)
        }
        for key, value in node.value:
            if isinstance(key, yaml.ScalarNode) and (
                    VERSION_KEY.fullmatch(key.value)
                    or key.value in ("node-version", "java-version", "EMSDK_MANAGER_COMMIT")):
                if not isinstance(value, yaml.ScalarNode) or not value.value:
                    raise ValueError(f"unresolved version for {key.value}")
                if key.value in ("node-version", "java-version") and not re.fullmatch(
                        r"\d+(?:\.\d+)+(?:\+\d+)?", value.value):
                    raise ValueError(f"unresolved version for {key.value}")
                if key.value == "EMSDK_MANAGER_COMMIT" and not COMMIT.fullmatch(value.value):
                    raise ValueError("invalid Emscripten SDK manager commit")
                yield key.value, value.value, siblings
            yield from yaml_version_entries(value)
    elif isinstance(node, yaml.SequenceNode):
        for child in node.value:
            yield from yaml_version_entries(child)


def yaml_versions(node):
    for key, value, _ in yaml_version_entries(node):
        yield key, value


def doxygen_digests(tree):
    digests = {}
    for node in tree.body:
        if not (isinstance(node, ast.Assign) and len(node.targets) == 1
                and isinstance(node.targets[0], ast.Name) and node.targets[0].id == "ARCHIVES"
                and isinstance(node.value, ast.Dict)):
            continue
        for key, value in zip(node.value.keys, node.value.values):
            if not (isinstance(key, ast.Tuple) and len(key.elts) == 2
                    and all(isinstance(item, ast.Constant) and isinstance(item.value, str)
                            for item in key.elts)
                    and isinstance(value, ast.Tuple) and len(value.elts) >= 2
                    and isinstance(value.elts[1], ast.Constant)
                    and isinstance(value.elts[1].value, str)):
                raise ValueError("unsupported Doxygen archive table")
            digests["-".join(item.value for item in key.elts)] = value.elts[1].value
    return digests


def pinned_tool_inventory(root):
    doxygen = root / "tools/cpp-reference/doxygen.py"
    tree = ast.parse(doxygen.read_text(encoding="utf-8"), filename=str(doxygen))
    values = [
        node.value.value for node in tree.body
        if isinstance(node, ast.Assign)
        and len(node.targets) == 1
        and isinstance(node.targets[0], ast.Name)
        and node.targets[0].id == "VERSION"
        and isinstance(node.value, ast.Constant)
        and isinstance(node.value.value, str)
    ]
    if len(values) != 1 or not re.fullmatch(r"\d+(?:\.\d+)+", values[0]):
        raise ValueError(f"invalid Doxygen version in {doxygen}")
    nvmrc = root / "tools/site/.nvmrc"
    node_version = nvmrc.read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"\d+(?:\.\d+)+", node_version):
        raise ValueError(f"invalid Node.js version in {nvmrc}")
    return [
        {"name": "doxygen", "version": values[0], "source": str(doxygen),
         "license": "NOASSERTION", "digests": doxygen_digests(tree)},
        {"name": "nodejs", "version": node_version, "source": str(nvmrc),
         "license": "NOASSERTION", "digests": {}},
    ]


def workflow_inventory(root):
    actions = {}
    tools = []
    files = sorted(root.glob("*.yml")) + sorted(root.glob("*.yaml"))
    if not files:
        raise ValueError("no workflow files found")
    for path in files:
        tree = yaml.compose(path.read_text(encoding="utf-8"), Loader=yaml.SafeLoader)
        for line, value in check_action_pins.uses_entries(tree):
            target = value.value if isinstance(value, yaml.ScalarNode) else ""
            if check_action_pins.LOCAL.fullmatch(target):
                continue
            if not check_action_pins.PINNED.fullmatch(target):
                raise ValueError(f"unsupported or unpinned action at {path}:{line}: {target}")
            name, sha = target.rsplit("@", 1)
            parts = name.split("/")
            source = f"https://github.com/{parts[0]}/{parts[1]}/tree/{sha}"
            if len(parts) > 2:
                source += "/" + "/".join(parts[2:])
            action = actions.setdefault(target, {
                "name": name, "version": sha, "source": source,
                "license": "NOASSERTION", "used_by": []
            })
            action["used_by"].append(f"{path}:{line}")
        for key, version, siblings in yaml_version_entries(tree):
            tools.append({
                "name": key, "version": version, "source": str(path), "license": "NOASSERTION",
                "digests": {name: value for name, value in sorted(siblings.items())
                            if "_SHA256" in name}
            })
    if not actions:
        raise ValueError("no remote actions found")
    return list(actions.values()), tools


def installed_inventory(root):
    packages = {}
    features = {}
    status_path = root / "vcpkg" / "status"
    for stanza in status_path.read_text(encoding="utf-8").split("\n\n"):
        fields = third_party.fields_from_stanza(stanza)
        if not fields:
            continue
        if not fields.get("Status"):
            raise ValueError("installed vcpkg entry lacks status")
        if fields["Status"] != "install ok installed":
            continue
        name, triplet, version = fields.get("Package"), fields.get("Architecture"), fields.get("Version")
        if not name or not triplet or not TRIPLET.fullmatch(name) or not TRIPLET.fullmatch(triplet):
            raise ValueError("invalid installed vcpkg package")
        key = (triplet, name)
        if fields.get("Feature"):
            feature = fields["Feature"]
            if not TRIPLET.fullmatch(feature) or feature in features.setdefault(key, set()):
                raise ValueError(f"invalid or duplicate feature for {name}:{triplet}")
            features[key].add(feature)
            continue
        if not version:
            raise ValueError(f"installed port lacks a version: {name}:{triplet}")
        if key in packages:
            raise ValueError(f"duplicate installed port: {name}:{triplet}")
        port_version = fields.get("Port-Version", "0")
        if port_version not in ("", "0"):
            version += f"#{port_version}"
        port, _ = third_party.package_expression(
            root / triplet / "share" / name / third_party.SPDX_DOC, name)
        if port.get("versionInfo") != version:
            raise ValueError(f"SPDX version mismatch for {name}:{triplet}")
        license_expression = port.get("licenseConcluded") or "NOASSERTION"
        if not isinstance(license_expression, str):
            raise ValueError(f"invalid SPDX licence for {name}:{triplet}")
        third_party.parse_expression(license_expression)
        packages[key] = {
            "name": name, "version": version, "triplet": triplet,
            "source": port.get("homepage") or port.get("downloadLocation") or "NOASSERTION",
            "license": license_expression,
            "spdx": str(root / triplet / "share" / name / third_party.SPDX_DOC)
        }
    if not packages:
        raise ValueError(f"no installed ports in {status_path}")
    spdx_packages = {
        (path.parent.parent.parent.name, path.parent.name)
        for path in root.glob("*/share/*/vcpkg.spdx.json")
    }
    if spdx_packages != set(packages) or not features.keys() <= packages.keys():
        raise ValueError("installed vcpkg status and SPDX documents disagree")
    for key, package in packages.items():
        package["features"] = sorted({"core"} | features.get(key, set()))
    return list(packages.values())


def load_known_gaps(path):
    entries = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(entries, list):
        raise ValueError("known coverage gaps must be a list")
    known = {}
    for entry in entries:
        if not isinstance(entry, dict) or set(entry) != {"gap", "issue"}:
            raise ValueError("each known coverage gap needs exactly a gap and an issue")
        gap, issue = entry["gap"], entry["issue"]
        if not isinstance(gap, str) or not re.fullmatch(r"[a-z][a-z0-9-]*", gap):
            raise ValueError(f"invalid coverage gap name: {gap!r}")
        if not isinstance(issue, int) or isinstance(issue, bool) or issue <= 0:
            raise ValueError(f"invalid issue for coverage gap {gap}")
        if gap in known:
            raise ValueError(f"duplicate coverage gap: {gap}")
        known[gap] = issue
    return known


def reason_of(entry, what, tool):
    reason = entry.get("none")
    if not isinstance(reason, str) or len(reason.split()) < 3 or set(entry) != {"none"}:
        raise ValueError(f"{what} for {tool} needs a reason of at least three words under 'none'")
    return reason


def load_tool_policy(path):
    entries = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(entries, list):
        raise ValueError("tool policy must be a list")
    policy = {}
    for entry in entries:
        if not isinstance(entry, dict) or set(entry) != {"tool", "advisories", "provenance"}:
            raise ValueError("each tool policy needs exactly a tool, advisories and provenance")
        tool, advisories, provenance = entry["tool"], entry["advisories"], entry["provenance"]
        if not isinstance(tool, str) or not TOOL_KEY.fullmatch(tool):
            raise ValueError(f"invalid tool name in the tool policy: {tool!r}")
        if tool in policy:
            raise ValueError(f"duplicate tool policy: {tool}")
        if not isinstance(advisories, dict) or not isinstance(provenance, dict):
            raise ValueError(f"invalid tool policy for {tool}")
        if set(advisories) == {"osv"}:
            packages = advisories["osv"]
            if not isinstance(packages, list) or not packages:
                raise ValueError(f"OSV packages for {tool} must be a non-empty list")
            for package in packages:
                if not isinstance(package, dict) or not isinstance(package.get("name"), str) \
                        or not package["name"]:
                    raise ValueError(f"OSV package for {tool} needs a name")
                if set(package) == {"name", "commit"} and package["commit"] is True:
                    continue
                if set(package) != {"name", "ecosystem", "prefix"} or not all(
                        isinstance(package[key], str) for key in ("ecosystem", "prefix")) \
                        or not package["ecosystem"]:
                    raise ValueError(f"invalid OSV package for {tool}")
        else:
            reason_of(advisories, "advisories", tool)
        if set(provenance) == {"sha256"}:
            keys = provenance["sha256"]
            if not isinstance(keys, list) or not keys or not all(
                    isinstance(key, str) and DIGEST_KEY.fullmatch(key) for key in keys):
                raise ValueError(f"provenance digests for {tool} must be a non-empty list of names")
        else:
            reason_of(provenance, "provenance", tool)
        policy[tool] = {"advisories": advisories, "provenance": provenance}
    return policy


def apply_tool_policy(tools, policy):
    names = {tool["name"] for tool in tools}
    if names - set(policy):
        raise ValueError("pinned tools without a tool policy: " + ", ".join(sorted(names - set(policy))))
    if set(policy) - names:
        raise ValueError("tool policies for tools that are no longer pinned: "
                         + ", ".join(sorted(set(policy) - names)))
    exceptions = {}
    for tool in tools:
        entry = policy[tool["name"]]
        provenance = entry["provenance"]
        if "sha256" in provenance:
            for key in provenance["sha256"]:
                matching = [digest for name, digest in tool.get("digests", {}).items()
                            if name == key or name.startswith(key + "_")]
                if not matching or not all(
                        isinstance(digest, str) and SHA256.fullmatch(digest) for digest in matching):
                    raise ValueError(
                        f"{tool['name']} in {tool['source']} lacks a valid SHA-256 under {key}")
        else:
            exceptions[(tool["name"], "provenance")] = provenance["none"]
        if "none" in entry["advisories"]:
            exceptions[(tool["name"], "advisories")] = entry["advisories"]["none"]
    return [{"tool": name, "kind": kind, "reason": reason}
            for (name, kind), reason in sorted(exceptions.items())]


def make_inventory(workflows, emsdk, swift, installed, root=None, known_gaps=None, tool_policy=None):
    actions, tools = workflow_inventory(workflows)
    if root is not None:
        tools.extend(pinned_tool_inventory(root))
    emsdk_version = emsdk.read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"\d+(?:\.\d+)+", emsdk_version):
        raise ValueError("invalid emsdk version")
    tools.append({"name": "emsdk", "version": emsdk_version, "source": str(emsdk),
                  "license": "NOASSERTION"})
    swift_data = json.loads(swift.read_text(encoding="utf-8"))
    dependencies = swift_data.get("dependencies")
    if not isinstance(dependencies, list):
        raise ValueError("Swift manifest dump lacks dependencies")
    installed_packages = installed_inventory(installed) if installed else []
    tool_exceptions = apply_tool_policy(tools, tool_policy) if tool_policy is not None else []
    gaps = [
        ("vcpkg-closures",
         "vcpkg dependency closures and advisory matching for every host and target triplet"),
        ("action-advisories", "GitHub Actions advisory matching for pinned commits"),
    ]
    if dependencies:
        gaps.append(("swift-dependencies", "Swift external dependencies and advisory matching"))
    known_gaps = known_gaps or {}
    stale = sorted(set(known_gaps) - {gap for gap, _ in gaps})
    if stale:
        raise ValueError("known coverage gaps no longer reported: " + ", ".join(
            f"{gap} (#{known_gaps[gap]})" for gap in stale))
    missing = [{"gap": gap, "scope": scope, "issue": known_gaps.get(gap)} for gap, scope in gaps]
    return {
        "actions": actions, "tools": tools, "tool_exceptions": tool_exceptions,
        "vcpkg_installed": installed_packages,
        "swift_package_name": swift_data.get("name"),
        "swift_dependencies": dependencies, "unscanned": missing
    }


def custom_scan_input(inventory, policy):
    packages = {}
    for action in inventory["actions"]:
        owner, repository, *_ = action["name"].split("/")
        name = f"github.com/{owner}/{repository}"
        commit = action["version"]
        packages[(name, commit)] = {"package": {"name": name, "commit": commit}}
    mapped = {tool for tool, entry in policy.items() if "osv" in entry["advisories"]}
    found = set()
    for tool in inventory["tools"]:
        if tool["name"] not in mapped:
            continue
        version = tool["version"]
        for package in policy[tool["name"]]["advisories"]["osv"]:
            if package.get("commit"):
                if not COMMIT.fullmatch(version):
                    raise ValueError(f"invalid commit for {tool['name']}")
                packages[(package["name"], version)] = {
                    "package": {"name": package["name"], "commit": version}}
                continue
            if not re.fullmatch(r"\d+(?:\.\d+)+", version):
                raise ValueError(f"unresolved version for {tool['name']}")
            versioned = package["prefix"] + version
            packages[(package["name"], versioned)] = {
                "package": {"name": package["name"], "ecosystem": package["ecosystem"],
                            "version": versioned}}
        found.add(tool["name"])
    if found != mapped:
        raise ValueError(f"missing mapped tool versions: {', '.join(sorted(mapped - found))}")
    return {"results": [{"packages": list(packages.values())}]}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--workflows", type=pathlib.Path, default=pathlib.Path(".github/workflows"))
    parser.add_argument("--emsdk", type=pathlib.Path, default=pathlib.Path("cmake/emsdk-version.txt"))
    parser.add_argument("--swift", type=pathlib.Path, required=True)
    parser.add_argument("--installed", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path, required=True)
    parser.add_argument("--custom-output", type=pathlib.Path)
    parser.add_argument("--known-gaps", type=pathlib.Path,
                        default=pathlib.Path("tools/ci/dependency_coverage_gaps.json"))
    parser.add_argument("--tool-policy", type=pathlib.Path,
                        default=pathlib.Path("tools/ci/dependency_tools.json"))
    args = parser.parse_args()
    try:
        args.output.unlink(missing_ok=True)
        if args.custom_output:
            args.custom_output.unlink(missing_ok=True)
        policy = load_tool_policy(args.tool_policy)
        inventory = make_inventory(args.workflows, args.emsdk, args.swift, args.installed,
                                   pathlib.Path("."), load_known_gaps(args.known_gaps), policy)
        args.output.write_text(json.dumps(inventory, indent=2) + "\n", encoding="utf-8")
        if args.custom_output:
            custom = custom_scan_input(inventory, policy)
            args.custom_output.write_text(json.dumps(custom, indent=2) + "\n", encoding="utf-8")
        for exception in inventory["tool_exceptions"]:
            print(f"::notice title=Dependency scan coverage::{exception['tool']} has no "
                  f"{'advisory source' if exception['kind'] == 'advisories' else 'verified download'}: "
                  f"{exception['reason']}")
        untracked = 0
        for gap in inventory["unscanned"]:
            if gap["issue"] is None:
                untracked += 1
                print(f"unscanned: {gap['scope']} (no tracking issue)", file=sys.stderr)
            else:
                print(f"::warning title=Dependency scan coverage::unscanned: {gap['scope']} "
                      f"(tracked by #{gap['issue']})")
        return 1 if untracked else 0
    except (OSError, ValueError, SyntaxError, TypeError, AttributeError, yaml.YAMLError,
            third_party.InventoryError) as error:
        print(f"inventory failed: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
