import json
import re

from emitters.base import EmitError, Emitter

SCALARS = {
    "boolean": ("Bool", "boolean"),
    "integer": ("Int", "integer"),
    "duration": ("Int", "integer"),
    "byte_size": ("Int", "integer"),
    "double": ("Double", "number"),
    "string": ("String", "text"),
    "string_list": ("[String]", "list"),
}

KEYWORDS = frozenset("""
    associatedtype class deinit enum extension fileprivate func import init inout
    internal let open operator private precedencegroup protocol public rethrows
    static struct subscript typealias var break case catch continue default defer
    do else fallthrough for guard if in repeat return switch throw where while as
    false is nil super self throws true try
""".split())

RESERVED = frozenset(("Type", "Protocol", "self", "Self"))

FORMATS = {
    "rgb_hex": "a colour in #RRGGBB form",
    "srt_streamid": "a string of up to 512 bytes",
    "aspect_ratio": "two integers from 1 to 10000 separated by a colon",
    "optional_aspect_ratio": ("an empty string or two integers from 1 to 10000 "
                              "separated by a colon"),
}

NAMESPACE = "LuxSettings"


def words(text):
    return [word for word in re.split(r"[^A-Za-z0-9]+", text) if word]


def type_name(text):
    name = "".join(word[:1].upper() + word[1:] for word in words(text))
    return "Value" + name if name[:1].isdigit() else name


def member_name(text):
    parts = words(text)
    if not parts:
        raise EmitError(f"{text!r} cannot be a Swift name")
    name = parts[0].lower() + "".join(
        part[:1].upper() + part[1:] for part in parts[1:])
    if name[:1].isdigit():
        name = "value" + name[:1].upper() + name[1:]
    if name in RESERVED:
        raise EmitError(f"{text!r} produces the reserved Swift name {name}")
    return name


def escaped(name):
    return f"`{name}`" if name in KEYWORDS else name


def literal(text):
    body = []
    for character in text:
        if character in "\\\"":
            body.append("\\" + character)
        elif " " <= character <= "~":
            body.append(character)
        else:
            body.append(f"\\u{{{ord(character):x}}}")
    return '"' + "".join(body) + '"'


def allowed_values(setting):
    choices = ", ".join(setting.values)
    if setting.type == "boolean":
        return "true or false"
    ranges = {
        "integer": "an integer",
        "duration": "whole milliseconds",
        "byte_size": "a byte count",
    }
    if setting.type in ranges:
        return (f"{ranges[setting.type]} from {setting.minimum} "
                f"to {setting.maximum}")
    if setting.type == "double":
        return (f"a finite number from {format(setting.minimum, 'g')} "
                f"to {format(setting.maximum, 'g')}")
    if setting.type == "enum":
        return f"one of: {choices}"
    if setting.type == "string":
        if setting.format in FORMATS:
            return FORMATS[setting.format]
        return f"one of: {choices}" if choices else "any string"
    if setting.type == "string_list":
        return (f"a comma-separated list of: {choices}" if choices
                else "a comma-separated list of strings")
    raise EmitError(f"{setting.key} has unsupported type {setting.type}")


def default_text(setting):
    if setting.default_state == "unset":
        return "unset"
    return json.dumps(setting.default, ensure_ascii=False)


class SwiftSettingsEmitter(Emitter):
    name = "swift_settings"

    def render(self, model):
        settings = self.settings(model)
        return {
            self.options["path"]: self.source(settings),
            self.options["cases_path"]: self.cases(settings),
        }

    def settings(self, model):
        platforms = self.options["platforms"]
        unknown = sorted(set(platforms) - set(model.platforms))
        if unknown:
            raise EmitError(f"unknown platforms {unknown}")
        indices = {model.platforms.index(platform) for platform in platforms}
        settings = [setting for setting in model.settings
                    if indices.intersection(setting.platforms)]
        self.check_names([member_name(setting.key) for setting in settings])
        self.check_names([type_name(setting.key) for setting in settings
                          if setting.type == "enum"])
        return settings

    def check_names(self, names):
        duplicates = sorted({name for name in names if names.count(name) > 1})
        if duplicates:
            raise EmitError(f"two settings produce the same name {duplicates}")

    def cases_of(self, setting):
        if not setting.values:
            raise EmitError(f"{setting.key} has no enum values")
        names = [member_name(value) for value in setting.values]
        self.check_names(names)
        return list(zip(names, setting.values))

    def value_type(self, setting):
        if setting.type == "enum":
            return (f"{NAMESPACE}.{type_name(setting.key)}",
                    "enumeration")
        try:
            return SCALARS[setting.type]
        except KeyError as error:
            raise EmitError(
                f"{setting.key} has unsupported type {setting.type}") from error

    def source(self, settings):
        lines = [f"public enum {NAMESPACE} {{"]
        for setting in settings:
            if setting.type != "enum":
                continue
            lines.append(f"    public enum {type_name(setting.key)}: "
                         "String, Sendable, CaseIterable {")
            for case, value in self.cases_of(setting):
                raw = "" if case == value else f" = {literal(value)}"
                lines.append(f"        case {escaped(case)}{raw}")
            lines += ["    }", ""]
        for setting in settings:
            swift_type, factory = self.value_type(setting)
            lines.append(f"    public static let "
                         f"{escaped(member_name(setting.key))} = "
                         f"LuxSettingKey<{swift_type}>.{factory}(")
            lines.append(f"        {literal(setting.key)},")
            lines.append("        allowedValues: "
                         f"{literal(allowed_values(setting))}")
            lines.append("    )")
        lines += ["}", ""]
        return "\n".join(lines)

    def cases(self, settings):
        lines = [
            "import LuxConsumer",
            "",
            "@MainActor",
            "func visitEveryLuxSetting(_ visitor: inout some LuxSettingVisitor)"
            " throws {",
        ]
        lines += [f"    try visitor.visit({NAMESPACE}."
                  f"{escaped(member_name(setting.key))})"
                  for setting in settings]
        lines += [
            "}",
            "",
            "@MainActor",
            "protocol LuxSettingVisitor {",
            "    mutating func visit<Value: Sendable & Equatable>"
            "(_ key: LuxSettingKey<Value>) throws",
            "}",
            "",
            f"let luxSettingCount = {len(settings)}",
            "",
        ]
        return "\n".join(lines)

    def documentation(self, model, module):
        pages = {f"{NAMESPACE}.md": self.page(f"{module}/{NAMESPACE}", [
            "A typed key for every setting that applies to iOS, iPadOS or "
            "tvOS, generated from the settings schema."])}
        for setting in self.settings(model):
            name = member_name(setting.key)
            lines = [setting.description, "",
                     f"The setting `{setting.key}` takes "
                     f"{allowed_values(setting)}. The default is "
                     f"`{default_text(setting)}`."]
            if setting.unit:
                lines[-1] += f" The unit is `{setting.unit}`."
            pages[f"LuxSettingsKey-{name}.md"] = self.page(
                f"{module}/{NAMESPACE}/{name}", lines)
            if setting.type != "enum":
                continue
            enum = type_name(setting.key)
            pages[f"LuxSettingsType-{enum}.md"] = self.page(
                f"{module}/{NAMESPACE}/{enum}",
                [f"The values of the setting `{setting.key}`."])
            for member, stem, abstract in (
                    ("hash(into:)", "hash-into",
                     "Adds the value to a hasher."),
                    ("hashValue", "hashValue", "The hash of the value.")):
                pages[f"LuxSettingsMember-{enum}-{stem}.md"] = self.page(
                    f"{module}/{NAMESPACE}/{enum}/{member}", [abstract])
            described = dict(setting.value_docs)
            for case, value in self.cases_of(setting):
                pages[f"LuxSettingsCase-{enum}-{case}.md"] = self.page(
                    f"{module}/{NAMESPACE}/{enum}/{case}", [described[value]])
        return pages

    def page(self, symbol, body):
        return "\n".join([f"# ``{symbol}``", "", *body, ""])
