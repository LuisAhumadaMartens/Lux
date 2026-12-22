from emitters.base import Emitter


class NativeThemeabilityEmitter(Emitter):
    name = "native_themeability"

    def render(self, model):
        directory = self.options["directory"]
        apple = self.entries(model, ("macos", "ios", "ipados", "tvos"))
        android = self.entries(model, ("android", "google_tv"))
        return {
            f"{directory}/SettingThemeability.swift": self.swift(apple),
            f"{directory}/SettingThemeability.kt": self.kotlin(android),
        }

    def entries(self, model, platforms):
        indices = {model.platforms.index(platform) for platform in platforms}
        return [(setting.key, setting.themeable) for setting in model.settings
                if setting.themeable != "no" and indices.intersection(setting.platforms)]

    def swift(self, entries):
        lines = [
            "enum SettingThemeability {",
            "    case no, optional, required",
            "",
            "    static func forKey(_ key: String) -> Self {",
            "        switch key {",
        ]
        lines += [f'        case "{key}": .{themeable}' for key, themeable in entries]
        lines += ["        default: .no", "        }", "    }", "}", ""]
        return "\n".join(lines)

    def kotlin(self, entries):
        lines = [
            "package cat.lux",
            "",
            "internal enum class SettingThemeability {",
            "  NO, OPTIONAL, REQUIRED;",
            "",
            "  companion object {",
            "    fun forKey(key: String): SettingThemeability = when (key) {",
        ]
        lines += [f'      "{key}" -> {themeable.upper()}' for key, themeable in entries]
        lines += ["      else -> NO", "    }", "  }", "}", ""]
        return "\n".join(lines)
