enum SettingThemeability {
    case no, optional, required

    static func forKey(_ key: String) -> Self {
        switch key {
        case "ui.controls.auto_hide_ms": .optional
        case "ui.layout.desktop": .optional
        case "ui.layout.mobile": .optional
        case "ui.layout.tv": .optional
        case "ui.video.fit": .optional
        default: .no
        }
    }
}
