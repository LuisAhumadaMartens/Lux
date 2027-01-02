enum SettingThemeability {
    case no, optional, required

    static func forKey(_ key: String) -> Self {
        switch key {
        case "text.caption_style.id": .optional
        case "ui.compact.ad_actions": .optional
        case "ui.compact.messages": .optional
        case "ui.compact.reconnect_bar_bottom_px": .optional
        case "ui.compact.reconnect_in_bar": .optional
        case "ui.compact.replay": .optional
        case "ui.compact.settings_menu": .optional
        case "ui.compact.statistics": .optional
        case "ui.compact.touch_seek_captions": .optional
        case "ui.controls.auto_hide_ms": .optional
        case "ui.controls.auto_hide_touch_ms": .optional
        case "ui.controls.auto_hide_tv_ms": .optional
        case "ui.controls.captions_button": .optional
        case "ui.controls.centre_play": .optional
        case "ui.controls.glass": .optional
        case "ui.controls.idle": .optional
        case "ui.controls.main_action": .optional
        case "ui.controls.quality_menu": .optional
        case "ui.controls.shadows": .optional
        case "ui.controls.skip_feedback": .optional
        case "ui.controls.spacing.bottom_px": .optional
        case "ui.controls.spacing.button_gap_px": .optional
        case "ui.controls.spacing.captions_px": .optional
        case "ui.controls.spacing.gap_px": .optional
        case "ui.controls.spacing.row_gap_px": .optional
        case "ui.controls.spacing.side_px": .optional
        case "ui.controls.touch_menu_cover_below_px": .optional
        case "ui.controls.touch_menu_inset_px": .optional
        case "ui.controls.volume_direction": .optional
        case "ui.controls.volume_side": .optional
        case "ui.focus.style": .optional
        case "ui.layout.desktop": .optional
        case "ui.layout.mobile": .optional
        case "ui.layout.tv": .optional
        case "ui.progress.ad_marks": .optional
        case "ui.progress.awake_height_px": .optional
        case "ui.progress.knob": .required
        case "ui.progress.near_opacity": .optional
        case "ui.progress.preview": .required
        case "ui.progress.proximity_px": .optional
        case "ui.progress.rest": .required
        case "ui.progress.rest_height_px": .optional
        case "ui.progress.rest_opacity": .optional
        case "ui.progress.segments": .required
        case "ui.progress.show_buffered": .optional
        case "ui.progress.wake": .required
        case "ui.scroll_on_line": .optional
        case "ui.size.aspect_ratio": .optional
        case "ui.size.dynamic.follow_ads": .optional
        case "ui.size.dynamic.max_aspect_ratio": .optional
        case "ui.size.dynamic.min_aspect_ratio": .optional
        case "ui.size.mode": .optional
        case "ui.spinner.delay_ms": .optional
        case "ui.spinner.size_px": .optional
        case "ui.surface.bottom_shade.height": .optional
        case "ui.surface.bottom_shade.near_strength": .optional
        case "ui.surface.bottom_shade.rest_strength": .optional
        case "ui.surface.bottom_shade.smallest_height": .optional
        case "ui.surface.glass.enabled": .optional
        case "ui.time.mode": .required
        case "ui.time.separator": .optional
        case "ui.time.toggle": .optional
        case "ui.touch.picture_tap": .optional
        case "ui.touch.play_button": .optional
        case "ui.video.fill.color": .required
        case "ui.video.fill.filter": .optional
        case "ui.video.fill.mode": .required
        case "ui.video.fit": .optional
        default: .no
        }
    }
}
