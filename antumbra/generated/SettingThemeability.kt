package cat.lux

internal enum class SettingThemeability {
  NO, OPTIONAL, REQUIRED;

  companion object {
    fun forKey(key: String): SettingThemeability = when (key) {
      "ui.controls.auto_hide_ms" -> OPTIONAL
      "ui.layout.desktop" -> OPTIONAL
      "ui.layout.mobile" -> OPTIONAL
      "ui.layout.tv" -> OPTIONAL
      "ui.size.aspect_ratio" -> OPTIONAL
      "ui.size.dynamic.follow_ads" -> OPTIONAL
      "ui.size.dynamic.max_aspect_ratio" -> OPTIONAL
      "ui.size.dynamic.min_aspect_ratio" -> OPTIONAL
      "ui.size.mode" -> OPTIONAL
      else -> NO
    }
  }
}
