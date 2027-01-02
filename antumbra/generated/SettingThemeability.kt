package cat.lux

internal enum class SettingThemeability {
  NO, OPTIONAL, REQUIRED;

  companion object {
    fun forKey(key: String): SettingThemeability = when (key) {
      "text.caption_style.id" -> OPTIONAL
      "ui.controls.auto_hide_ms" -> OPTIONAL
      "ui.controls.auto_hide_touch_ms" -> OPTIONAL
      "ui.controls.auto_hide_tv_ms" -> OPTIONAL
      "ui.controls.idle" -> OPTIONAL
      "ui.layout.desktop" -> OPTIONAL
      "ui.layout.mobile" -> OPTIONAL
      "ui.layout.tv" -> OPTIONAL
      "ui.progress.knob" -> REQUIRED
      "ui.progress.preview" -> REQUIRED
      "ui.progress.proximity_px" -> OPTIONAL
      "ui.progress.rest" -> REQUIRED
      "ui.progress.segments" -> REQUIRED
      "ui.progress.wake" -> REQUIRED
      "ui.size.aspect_ratio" -> OPTIONAL
      "ui.size.dynamic.follow_ads" -> OPTIONAL
      "ui.size.dynamic.max_aspect_ratio" -> OPTIONAL
      "ui.size.dynamic.min_aspect_ratio" -> OPTIONAL
      "ui.size.mode" -> OPTIONAL
      "ui.spinner.delay_ms" -> OPTIONAL
      "ui.surface.glass.enabled" -> OPTIONAL
      "ui.time.mode" -> REQUIRED
      "ui.time.toggle" -> OPTIONAL
      else -> NO
    }
  }
}
