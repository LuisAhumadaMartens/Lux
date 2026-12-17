import argparse
import json
import pathlib
import sys
import urllib.parse


class SbomError(Exception):
    pass


ROOT_REF = "lux"
NO_ASSERTION = "NOASSERTION"


def quote(value):
    return urllib.parse.quote(value, safe="-._~")


def property_list(pairs):
    unique = {(name, value) for name, value in pairs if isinstance(value, str) and value}
    return [{"name": name, "value": value} for name, value in sorted(unique)]


def expression_entries(expression):
    if not isinstance(expression, str) or not expression.strip():
        raise SbomError("a vcpkg port has no licence expression")
    expression = expression.strip()
    if expression == NO_ASSERTION:
        return [{"license": {"name": NO_ASSERTION}}]
    return [{"expression": expression}]


def read_json(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise SbomError(f"cannot read {path}: {error}") from error


def lockfile_components(sbom, problems):
    if not isinstance(sbom, dict) or sbom.get("bomFormat") != "CycloneDX":
        raise SbomError("the lockfile SBOM is not CycloneDX")
    components = sbom.get("components")
    if not isinstance(components, list) or not components:
        raise SbomError("the lockfile SBOM has no components")
    result = []
    for component in components:
        if not isinstance(component, dict) or not isinstance(component.get("purl"), str):
            raise SbomError("a lockfile SBOM component lacks a package URL")
        purl = component["purl"]
        if not component.get("licenses"):
            problems.append(f"lockfile package without a licence: {purl}")
        merged = dict(component)
        merged["bom-ref"] = purl
        result.append(merged)
    return result


def action_component(action):
    parts = action["name"].split("/")
    if len(parts) < 2:
        raise SbomError(f"invalid action name: {action['name']}")
    purl = f"pkg:github/{quote(parts[0])}/{quote(parts[1])}@{quote(action['version'])}"
    if len(parts) > 2:
        purl += "#" + "/".join(quote(part) for part in parts[2:])
    return {
        "type": "library",
        "bom-ref": purl,
        "name": action["name"],
        "version": action["version"],
        "purl": purl,
        "licenses": expression_entries(action.get("license", NO_ASSERTION)),
        "properties": property_list(
            [("lux:source", action.get("source")), ("lux:kind", "github-action")]
            + [("lux:used-by", item) for item in action.get("used_by", [])]),
    }


def tool_components(tools):
    merged = {}
    for tool in tools:
        key = tool["name"], tool["version"]
        purl = f"pkg:generic/{quote(tool['name'])}@{quote(tool['version'])}"
        component = merged.setdefault(key, {
            "type": "application",
            "bom-ref": purl,
            "name": tool["name"],
            "version": tool["version"],
            "purl": purl,
            "licenses": expression_entries(tool.get("license", NO_ASSERTION)),
            "sources": set(),
        })
        component["sources"].add(tool.get("source"))
    result = []
    for component in merged.values():
        sources = component.pop("sources")
        component["properties"] = property_list(
            [("lux:kind", "pinned-tool")] + [("lux:source", item) for item in sources])
        result.append(component)
    return result


def swift_components(inventory, problems):
    name = inventory.get("swift_package_name")
    if not isinstance(name, str) or not name:
        raise SbomError("the coverage inventory lacks the Swift package name")
    dependencies = inventory.get("swift_dependencies")
    if not isinstance(dependencies, list):
        raise SbomError("the coverage inventory lacks the Swift dependency list")
    if dependencies:
        problems.append(f"{len(dependencies)} Swift external dependencies are not inventoried")
    return [{
        "type": "application",
        "bom-ref": f"swift-package:{name}",
        "name": name,
        "properties": property_list([("lux:kind", "swift-package")]),
    }]


def native_components(paths, problems):
    merged = {}
    labels = []
    for path in paths:
        label = path.parent.name
        ports = read_json(path)
        if not isinstance(ports, list) or not ports:
            raise SbomError(f"{path} lists no installed vcpkg ports")
        labels.append(label)
        for port in ports:
            for field in ("name", "version", "triplet", "source", "license"):
                if not isinstance(port.get(field), str) or not port[field]:
                    raise SbomError(f"{path} has a port without a {field}")
            purl = (f"pkg:generic/{quote(port['name'])}@{quote(port['version'])}"
                    f"?vcpkg_triplet={quote(port['triplet'])}")
            component = merged.setdefault(purl, {
                "type": "library",
                "bom-ref": purl,
                "name": port["name"],
                "version": port["version"],
                "purl": purl,
                "licenses": expression_entries(port["license"]),
                "triplet": port["triplet"],
                "source": port["source"],
                "features": set(),
                "inventories": set(),
            })
            if component["licenses"] != expression_entries(port["license"]):
                problems.append(f"conflicting licences for {purl}")
            component["features"].update(port.get("features", []))
            component["inventories"].add(label)
            if port["license"] == NO_ASSERTION:
                print(f"no licence recorded for {port['name']}:{port['triplet']}", file=sys.stderr)
    result = []
    for component in merged.values():
        pairs = [
            ("lux:kind", "vcpkg-port"),
            ("lux:vcpkg-triplet", component.pop("triplet")),
            ("lux:source", component.pop("source")),
        ]
        pairs += [("lux:vcpkg-feature", item) for item in component.pop("features")]
        pairs += [("lux:inventory", item) for item in component.pop("inventories")]
        component["properties"] = property_list(pairs)
        result.append(component)
    return result, sorted(set(labels))


def build_sbom(lockfile_sbom, coverage, native_inventories, version, problems):
    if not native_inventories:
        raise SbomError("no vcpkg closure inventory was supplied")
    if not isinstance(coverage, dict):
        raise SbomError("the coverage inventory is not an object")
    for key in ("actions", "tools"):
        if not isinstance(coverage.get(key), list) or not coverage[key]:
            raise SbomError(f"the coverage inventory has no {key}")
    native, labels = native_components(native_inventories, problems)
    components = (
        lockfile_components(lockfile_sbom, problems)
        + [action_component(item) for item in coverage["actions"]]
        + tool_components(coverage["tools"])
        + swift_components(coverage, problems)
        + native
    )
    references = {}
    for component in components:
        reference = component["bom-ref"]
        if reference in references:
            problems.append(f"duplicate component reference: {reference}")
        references[reference] = component
    ordered = [references[key] for key in sorted(references)]
    return {
        "bomFormat": "CycloneDX",
        "specVersion": "1.6",
        "version": 1,
        "metadata": {
            "component": {
                "type": "application",
                "bom-ref": ROOT_REF,
                "name": "lux",
                "version": version,
            },
            "properties": property_list(
                [("lux:sbom-scope",
                  "npm and pnpm lockfiles, CI Python requirements, vcpkg closures, "
                  "GitHub Actions, pinned tools and the Swift package")]
                + [("lux:vcpkg-inventory", label) for label in labels]),
        },
        "components": ordered,
        "dependencies": [{"ref": ROOT_REF, "dependsOn": [item["bom-ref"] for item in ordered]}],
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--lockfile-sbom", required=True, type=pathlib.Path)
    parser.add_argument("--coverage-inventory", required=True, type=pathlib.Path)
    parser.add_argument("--native-inventory", action="append", default=[], type=pathlib.Path)
    parser.add_argument("--version", default="unreleased")
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    problems = []
    try:
        sbom = build_sbom(read_json(args.lockfile_sbom), read_json(args.coverage_inventory),
                          sorted(args.native_inventory), args.version, problems)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(sbom, indent=2) + "\n", encoding="utf-8")
    except (OSError, SbomError, KeyError, TypeError, AttributeError) as error:
        print(f"project SBOM failed: {error}", file=sys.stderr)
        return 2
    for problem in problems:
        print(f"project SBOM incomplete: {problem}", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
