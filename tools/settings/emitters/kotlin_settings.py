import json

from emitters.base import EmitError, Emitter

SCALARS = {
    "boolean": ("Boolean", "booleanSetting"),
    "integer": ("Long", "longSetting"),
    "duration": ("Long", "longSetting"),
    "byte_size": ("Long", "longSetting"),
    "double": ("Double", "doubleSetting"),
    "string": ("String", "stringSetting"),
    "string_list": ("List<String>", "stringListSetting"),
}


def pascal(text):
    parts = text.replace("-", "_").replace(".", "_").split("_")
    name = "".join(part[:1].upper() + part[1:] for part in parts)
    return "Value" + name if name[:1].isdigit() else name


def constant(key):
    return key.replace(".", "_").upper()


class KotlinSettingsEmitter(Emitter):
    name = "kotlin_settings"

    def render(self, model):
        platforms = self.options["platforms"]
        unknown = sorted(set(platforms) - set(model.platforms))
        if unknown:
            raise EmitError(f"unknown platforms {unknown}")
        indices = {model.platforms.index(platform) for platform in platforms}
        settings = [setting for setting in model.settings
                    if indices.intersection(setting.platforms)]
        enums = [setting for setting in settings if setting.type == "enum"]
        self.check_names([pascal(setting.key) for setting in enums])
        self.check_names([constant(setting.key) for setting in settings])
        factories = sorted({"enumSetting" if setting.type == "enum"
                            else self.scalar(setting)[1] for setting in settings})
        imports = sorted(["LuxSettingKey", *factories]
                         + (["LuxSettingValue"] if enums else []))
        lines = ["package cat.lux.settings", ""]
        lines += [f"import cat.lux.core.{name}" for name in imports]
        lines.append("")
        for setting in enums:
            lines += self.enum(setting)
        lines.append("public object LuxSettings {")
        for setting in settings:
            lines += self.key(setting)
        lines.append("  @JvmStatic")
        lines.append("  public val all: List<LuxSettingKey<*>>")
        lines.append("    get() = listOf(")
        lines += [f"      {constant(setting.key)}," for setting in settings]
        lines += ["    )", "}", ""]
        return {self.options["path"]: "\n".join(lines)}

    def check_names(self, names):
        duplicates = sorted({name for name in names if names.count(name) > 1})
        if duplicates:
            raise EmitError(f"two settings produce the same name {duplicates}")

    def scalar(self, setting):
        try:
            return SCALARS[setting.type]
        except KeyError as error:
            raise EmitError(
                f"{setting.key} has unsupported type {setting.type}") from error

    def enum(self, setting):
        if not setting.values:
            raise EmitError(f"{setting.key} has no enum values")
        self.check_names([pascal(value) for value in setting.values])
        lines = [f"public enum class {pascal(setting.key)}("
                 "override val value: String) : LuxSettingValue {"]
        lines += [f"  {pascal(value)}({json.dumps(value)})," for value in setting.values]
        lines += ["}", ""]
        return lines

    def key(self, setting):
        name = constant(setting.key)
        literal = json.dumps(setting.key)
        if setting.type == "enum":
            kotlin_type = pascal(setting.key)
            value = f"enumSetting({literal}, {kotlin_type}.entries)"
        else:
            kotlin_type, factory = self.scalar(setting)
            value = f"{factory}({literal})"
        return ["  @JvmField",
                f"  public val {name}: LuxSettingKey<{kotlin_type}> = {value}"]
