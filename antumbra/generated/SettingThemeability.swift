enum SettingThemeability {
    case no, optional, required

    static func forKey(_ key: String) -> Self {
        switch key {
        case "ui.controls.auto_hide_ms": .optional
        case "ui.layout.desktop": .optional
        case "ui.layout.mobile": .optional
        case "ui.layout.tv": .optional
        case "ui.size.aspect_ratio": .optional
        case "ui.size.dynamic.follow_ads": .optional
        case "ui.size.dynamic.max_aspect_ratio": .optional
        case "ui.size.dynamic.min_aspect_ratio": .optional
        case "ui.size.mode": .optional
        default: .no
        }
    }
}
