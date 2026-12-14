import argparse
from pathlib import Path
import re
import sys
import tomllib

ROOT = Path(__file__).resolve().parents[2]
SOURCE = "umbra/player/url_player_emulation.toml"
CONFORMANCE = "umbra/player/conformance.toml"
FEATURES_HEADER = ("penumbra/interface/include/penumbra/interface/"
                   "url_player_types.h")
SETTINGS = "settings/schema"
TEST_ROOT = "test"
PAGE = "docs/reference/url-player-emulation.md"
TABLE = ("umbra/pipeline/internal_include/umbra/pipeline/"
         "url_player_emulation_table.h")
KINDS = ("attribute", "method", "event", "extension")
SUPPORT = ("full", "emulated", "gap")
APPLIES = ("always", "without_feature", "by_value")
MEMBER_FIELDS = {"kind", "name", "support", "note"}
GAP_FIELDS = {"id", "kind", "member", "applies", "feature", "description",
              "tests"}
SETTING_FIELDS = {"prefix", "reason"}
IDENTIFIER = re.compile(r"^[a-z][a-z0-9]*(_[a-z0-9]+)*$")
TEST_PATTERN = re.compile(r"^\s*TEST(?:_F|_P)?\s*\(\s*(\w+)\s*,\s*(\w+)\s*\)",
                          re.MULTILINE)
SECTIONS = (("attribute", "Attributes"), ("method", "Methods"),
            ("event", "Events"), ("extension", "Extensions"))
SUPPORT_TEXT = {"full": "full", "emulated": "emulated", "gap": "API gap"}
APPLIES_TEXT = {"always": "Always", "by_value": "By value"}


def text(record, field, owner):
    value = record.get(field)
    if not isinstance(value, str) or not value:
        raise ValueError(f"{owner}: {field} must be a non-empty string")
    return value


def load(path):
    with Path(path).open("rb") as stream:
        source = tomllib.load(stream)
    if (set(source) != {"version", "member", "gap", "unhonoured_setting"}
            or type(source["version"]) is not int or source["version"] != 1):
        raise ValueError("emulation source requires version 1, members, gaps "
                         "and unhonoured settings")
    members, gaps, settings = (source["member"], source["gap"],
                               source["unhonoured_setting"])
    for records in (members, gaps, settings):
        if not isinstance(records, list) or not records or not all(
                isinstance(record, dict) for record in records):
            raise ValueError("emulation source has an empty or invalid table")
    seen = set()
    for member in members:
        if not {"kind", "name", "support"} <= set(member) <= MEMBER_FIELDS:
            raise ValueError("member has missing or unknown fields")
        name = text(member, "name", "member")
        if member["kind"] not in KINDS or member["support"] not in SUPPORT:
            raise ValueError(f"{name}: invalid kind or support")
        if (member["kind"], name) in seen:
            raise ValueError(f"{name}: duplicate {member['kind']} member")
        seen.add((member["kind"], name))
        if "note" in member:
            text(member, "note", name)
        elif member["support"] != "full":
            raise ValueError(f"{name}: a member that is not fully supported "
                             "needs a note")
    identifiers = set()
    for gap in gaps:
        if not (GAP_FIELDS - {"feature"}) <= set(gap) <= GAP_FIELDS:
            raise ValueError("gap has missing or unknown fields")
        identifier = text(gap, "id", "gap")
        if not IDENTIFIER.match(identifier) or identifier in identifiers:
            raise ValueError(f"{identifier}: gap id is invalid or repeated")
        identifiers.add(identifier)
        text(gap, "description", identifier)
        if gap["applies"] not in APPLIES:
            raise ValueError(f"{identifier}: invalid applies value")
        if (gap["applies"] == "without_feature") != ("feature" in gap):
            raise ValueError(f"{identifier}: a feature is named exactly when "
                             "the gap applies without a feature")
        if (gap["kind"], gap["member"]) not in seen:
            raise ValueError(f"{identifier}: gap names an unknown member")
        tests = gap["tests"]
        if (not isinstance(tests, list) or not tests or not all(
                isinstance(item, str) and item for item in tests)):
            raise ValueError(f"{identifier}: a gap names its covering tests")
    prefixes = []
    for setting in settings:
        if set(setting) != SETTING_FIELDS:
            raise ValueError("unhonoured setting has missing or unknown "
                             "fields")
        prefix = text(setting, "prefix", "unhonoured setting")
        text(setting, "reason", prefix)
        prefixes.append(prefix)
    if prefixes != sorted(set(prefixes)):
        raise ValueError("unhonoured setting prefixes must be sorted and "
                         "unique")
    return members, gaps, settings


def implemented_rows(path):
    with Path(path).open("rb") as stream:
        rows = tomllib.load(stream)["row"]
    return [(row["kind"], row["name"]) for row in rows
            if row["status"] == "implemented"]


def features(header_text):
    body = header_text.split("struct UrlPlayerFeatures {", 1)[1]
    body = body.split("friend", 1)[0]
    return re.findall(r"bool (\w+) = false;", body)


def setting_keys(directory):
    keys = []
    for path in sorted(Path(directory).glob("*.toml")):
        with path.open("rb") as stream:
            keys += [record["key"] for record in tomllib.load(stream)[
                "settings"]]
    return keys


def known_tests(root):
    found = set()
    for path in Path(root).rglob("*.cc"):
        for suite, name in TEST_PATTERN.findall(path.read_text()):
            found.add(f"{suite}.{name}")
    return found


def verify(members, gaps, settings, rows, feature_names, keys, tests):
    errors = []
    listed = [(member["kind"], member["name"]) for member in members]
    for row in rows:
        if row not in listed:
            errors.append(f"{row[0]} {row[1]} has no emulation row")
    for row in listed:
        if row not in rows:
            errors.append(f"{row[0]} {row[1]} is not an implemented "
                          "conformance row")
    if not errors and listed != rows:
        errors.append("emulation rows must follow the conformance order")
    for member in members:
        always = [gap for gap in gaps
                  if (gap["kind"], gap["member"]) == (member["kind"],
                                                      member["name"])
                  and gap["applies"] == "always"]
        if (member["support"] == "gap") != bool(always):
            errors.append(f"{member['name']}: support is 'gap' exactly when "
                          "a gap always applies")
    for gap in gaps:
        if "feature" in gap and gap["feature"] not in feature_names:
            errors.append(f"{gap['id']}: unknown feature {gap['feature']}")
        for test in gap["tests"]:
            if test not in tests:
                errors.append(f"{gap['id']}: test {test} does not exist")
    for setting in settings:
        prefix = setting["prefix"]
        if not any(key == prefix or (prefix.endswith(".")
                                     and key.startswith(prefix))
                   for key in keys):
            errors.append(f"unhonoured setting {prefix} matches no key")
    return errors


def pascal(identifier):
    return "".join(part.title() for part in identifier.split("_"))


def pack(fields):
    line = "    {" + ", ".join(fields) + "},"
    if len(line) <= 80:
        return [line]
    lines = ["     " + field + "," for field in fields]
    lines[0] = "    {" + fields[0] + ","
    lines[-1] = "     " + fields[-1] + "},"
    return lines


def render_table(members, gaps, settings, feature_names):
    lines = [
        "#ifndef UMBRA_PIPELINE_URL_PLAYER_EMULATION_TABLE_H_",
        "#define UMBRA_PIPELINE_URL_PLAYER_EMULATION_TABLE_H_", "",
        "#include <array>", "#include <cstdint>", "#include <string_view>",
        "", "namespace umbra::pipeline {", "",
        "enum class UrlPlayerSupport : uint8_t { kFull, kEmulated, kGap };",
        "",
        "enum class UrlPlayerGapRule : uint8_t {", "  kAlways,",
        "  kWithoutFeature,", "  kByValue,", "};", "",
        "enum class UrlPlayerFeature : uint8_t {", "  kNone,",
        *[f"  k{pascal(name)}," for name in feature_names], "};", "",
        "enum class UrlPlayerGap : uint8_t {",
        *[f"  k{pascal(gap['id'])}," for gap in gaps], "};", "",
        "struct UrlPlayerMemberRow {", "  std::string_view kind;",
        "  std::string_view name;", "  UrlPlayerSupport support;", "};", "",
        "struct UrlPlayerGapRow {", "  UrlPlayerGap gap;",
        "  std::string_view id;", "  std::string_view kind;",
        "  std::string_view member;", "  UrlPlayerGapRule rule;",
        "  UrlPlayerFeature feature;", "};", "",
        f"inline constexpr std::array<UrlPlayerMemberRow, {len(members)}> "
        "kUrlPlayerMembers{{"]
    for member in members:
        lines += pack([
            f'.kind = "{member["kind"]}"', f'.name = "{member["name"]}"',
            f'.support = UrlPlayerSupport::k{member["support"].title()}'])
    lines += ["}};", "",
              f"inline constexpr std::array<UrlPlayerGapRow, {len(gaps)}> "
              "kUrlPlayerGaps{{"]
    for gap in gaps:
        lines += pack([
            f'.gap = UrlPlayerGap::k{pascal(gap["id"])}',
            f'.id = "{gap["id"]}"', f'.kind = "{gap["kind"]}"',
            f'.member = "{gap["member"]}"',
            f'.rule = UrlPlayerGapRule::k{pascal(gap["applies"])}',
            '.feature = UrlPlayerFeature::'
            f'k{pascal(gap.get("feature", "none"))}'])
    lines += ["}};", "",
              f"inline constexpr std::array<std::string_view, {len(settings)}"
              "> kUrlPlayerUnhonouredSettings{{"]
    lines += [f'    "{setting["prefix"]}",' for setting in settings]
    lines += ["}};", "", "}", "", "#endif", ""]
    return "\n".join(lines)


def gap_cell(member, gaps):
    cells = []
    for gap in gaps:
        if (gap["kind"], gap["member"]) != (member["kind"], member["name"]):
            continue
        when = (f"Without `{gap['feature']}`" if "feature" in gap
                else APPLIES_TEXT[gap["applies"]])
        cells.append(f"`{gap['id']}` ({when.lower()})")
    return "<br>".join(cells) or "-"


def render_page(members, gaps, settings):
    counts = {support: sum(1 for member in members
                           if member["support"] == support)
              for support in SUPPORT}
    lines = [
        "# URL-player emulation", "",
        f"Generated from `{SOURCE}` by "
        "`tools/url_player_emulation/generate.py`.",
        "Never edit this page by hand ([ADR-0022](../adr/0022-documentation-"
        "site-and-api-reference.md)).", "",
        "A session on the URL-player path ([ADR-0045](../adr/0045-render-"
        "apple-playback-from-sample-buffers-with-an-avplayer-capability-in-"
        "m7.md), [URL player](../architecture/url-player.md)) hands the "
        "stream URL to the platform's own player, `AVPlayer` on Apple "
        "platforms. This page lists what each implemented member of the "
        "[HTMLMediaElement-shaped API](html-media-element-conformance.md) "
        "does on that path. The generator fails when an implemented "
        "conformance row has no row here, so the table cannot drift from the "
        "API.", "",
        f"Of {len(members)} implemented members, {counts['full']} behave as "
        f"on the pipeline path, {counts['emulated']} are emulated with the "
        f"deviation in the Notes column and {counts['gap']} cannot be "
        "honoured.", "",
        "- **full**: the member behaves as on the pipeline path.",
        "- **emulated**: the member works with the stated deviation.",
        "- **API gap**: the member cannot be honoured. The call fails and a "
        "`warning` event carries the `UrlPlayerApiGap` error "
        "([error catalogue](error-catalogue.md)), whose context names the "
        "member and the gap. Playback continues.", "",
        "A member can also carry a conditional gap: one that applies only on "
        "a port that does not declare a feature, or only for some values.",
        ""]
    for kind, title in SECTIONS:
        lines += [f"## {title}", "", "| Name | Support | Gaps | Notes |",
                  "|------|---------|------|-------|"]
        for member in members:
            if member["kind"] != kind:
                continue
            lines.append(
                f"| `{member['name']}` | {SUPPORT_TEXT[member['support']]} | "
                f"{gap_cell(member, gaps)} | {member.get('note', '')} |")
        lines.append("")
    lines += ["## API gaps", "",
              "| Gap | Member | Applies | Description | Tests |",
              "|-----|--------|---------|-------------|-------|"]
    for gap in gaps:
        applies = (f"Without `{gap['feature']}`" if "feature" in gap
                   else APPLIES_TEXT[gap["applies"]])
        tests = "<br>".join(f"`{item}`" for item in gap["tests"])
        lines.append(
            f"| `{gap['id']}` | `{gap['member']}` | {applies} | "
            f"{gap['description']} | {tests} |")
    lines += ["", "## Settings that are not honoured", "",
              "A key that equals a prefix below, or starts with a prefix "
              "that ends in a full stop, steers Umbra's own pipeline. On the "
              "URL-player path it has no effect, and setting it explicitly "
              "is the `unhonoured_setting` gap.", "",
              "| Prefix | Reason |", "|--------|--------|"]
    lines += [f"| `{setting['prefix']}` | {setting['reason']} |"
              for setting in settings]
    lines.append("")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        members, gaps, settings = load(ROOT / SOURCE)
        feature_names = features((ROOT / FEATURES_HEADER).read_text())
        errors = verify(members, gaps, settings,
                        implemented_rows(ROOT / CONFORMANCE), feature_names,
                        setting_keys(ROOT / SETTINGS),
                        known_tests(ROOT / TEST_ROOT))
        if errors:
            raise ValueError("\n".join(errors))
        outputs = {PAGE: render_page(members, gaps, settings),
                   TABLE: render_table(members, gaps, settings,
                                       feature_names)}
        for name, content in outputs.items():
            path = ROOT / name
            if args.check:
                if not path.is_file() or path.read_text() != content:
                    raise ValueError(f"stale generated file: {name}")
            else:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(content)
    except (ValueError, OSError, IndexError, KeyError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
