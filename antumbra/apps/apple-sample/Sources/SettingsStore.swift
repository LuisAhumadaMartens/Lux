import Foundation
import LuxConsumer
import Observation

struct SettingDescriptor: Decodable, Identifiable {
    let key: String
    let group: String
    let control: String
    let values: [String]
    let rangeMessage: String
    let unit: String
    let description: String
    let apply: String
    let secret: Bool
    let platforms: [String]

    var id: String { key }

    static func bundled() -> [SettingDescriptor] {
        #if os(tvOS)
        let platform = "tvos"
        #else
        let platform = "ios"
        #endif
        guard let url = Bundle.main.url(forResource: "settings", withExtension: "json"),
              let data = try? Data(contentsOf: url),
              let descriptors = try? JSONDecoder().decode([SettingDescriptor].self, from: data) else {
            return []
        }
        return descriptors.filter { $0.platforms.contains(platform) }
    }
}

@MainActor
@Observable
final class SettingsStore {
    private static let storageKey = "cat.lux.sample.settings"

    let descriptors = SettingDescriptor.bundled()
    private(set) var overrides: [String: String]
    private(set) var errors: [String: String] = [:]
    private(set) var revision = 0

    @ObservationIgnored private let probe: LuxPlayer?
    @ObservationIgnored private let persists: Bool

    init(options: LaunchOptions) {
        persists = options.settings.isEmpty && !options.report
        let stored = persists ? UserDefaults.standard.dictionary(forKey: Self.storageKey) as? [String: String] : nil
        overrides = (stored ?? [:]).merging(options.settings) { _, launch in launch }
        probe = try? LuxPlayer()
        for (key, value) in overrides {
            try? probe?.setSetting(value, for: key)
        }
    }

    func value(for key: String) -> String {
        _ = revision
        return (try? probe?.setting(for: key)) ?? overrides[key] ?? ""
    }

    func set(_ value: String, for descriptor: SettingDescriptor) {
        do {
            try probe?.setSetting(value, for: descriptor.key)
            overrides[descriptor.key] = value
            errors[descriptor.key] = nil
            save()
        } catch {
            errors[descriptor.key] =
                descriptor.rangeMessage.isEmpty ? "\(descriptor.key) refused that value." : descriptor.rangeMessage
        }
        revision += 1
    }

    func reset(_ descriptor: SettingDescriptor) {
        try? probe?.resetUserSetting(for: descriptor.key)
        overrides[descriptor.key] = nil
        errors[descriptor.key] = nil
        save()
        revision += 1
    }

    private func save() {
        guard persists else { return }
        let secrets = Set(descriptors.filter(\.secret).map(\.key))
        UserDefaults.standard.set(overrides.filter { !secrets.contains($0.key) }, forKey: Self.storageKey)
    }
}
