import SwiftUI

struct SettingsScreen: View {
    let store: SettingsStore

    @State private var search = ""

    var body: some View {
        List {
            ForEach(groups, id: \.name) { group in
                Section(group.name) {
                    ForEach(group.settings) { descriptor in
                        NavigationLink {
                            SettingScreen(store: store, descriptor: descriptor)
                        } label: {
                            VStack(alignment: .leading) {
                                Text(descriptor.key)
                                Text(descriptor.secret ? "hidden" : store.value(for: descriptor.key))
                                    .font(.caption)
                                    .foregroundStyle(store.overrides[descriptor.key] == nil ? .secondary : .primary)
                            }
                        }
                        .accessibilityIdentifier("sample.setting.\(descriptor.key)")
                    }
                }
            }
        }
        .navigationTitle("Settings")
        .searchable(text: $search)
    }

    private var groups: [(name: String, settings: [SettingDescriptor])] {
        let matching = store.descriptors.filter { search.isEmpty || $0.key.localizedCaseInsensitiveContains(search) }
        return Dictionary(grouping: matching, by: \.group)
            .sorted { $0.key < $1.key }
            .map { ($0.key, $0.value) }
    }
}

struct SettingScreen: View {
    let store: SettingsStore
    let descriptor: SettingDescriptor

    @State private var draft = ""

    var body: some View {
        Form {
            Section {
                editor
                if let error = store.errors[descriptor.key] {
                    Text(error)
                        .foregroundStyle(.red)
                        .accessibilityIdentifier("sample.setting.error")
                }
                Button("Reset to default") {
                    store.reset(descriptor)
                    reload()
                }
                .disabled(store.overrides[descriptor.key] == nil)
            } footer: {
                Text(footer)
            }
        }
        .navigationTitle(descriptor.key)
        .onAppear(perform: reload)
    }

    @ViewBuilder
    private var editor: some View {
        switch descriptor.control {
        case "switch":
            Toggle(
                "Enabled",
                isOn: Binding(
                    get: { store.value(for: descriptor.key) == "true" },
                    set: { store.set($0 ? "true" : "false", for: descriptor) }))
        case "select":
            Picker(
                "Value",
                selection: Binding(
                    get: { store.value(for: descriptor.key) },
                    set: { store.set($0, for: descriptor) })
            ) {
                ForEach(descriptor.values, id: \.self) { value in
                    Text(value).tag(value)
                }
            }
        default:
            if descriptor.secret {
                SecureField("Value", text: $draft)
                    .onSubmit(apply)
            } else {
                TextField(descriptor.unit.isEmpty ? "Value" : descriptor.unit, text: $draft)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .onSubmit(apply)
                    .accessibilityIdentifier("sample.setting.field")
            }
            Button("Apply", action: apply)
        }
    }

    private var footer: String {
        let when =
            switch descriptor.apply {
            case "live": "Applies to the next stream you open."
            case "next_load": "Applies when the next stream loads."
            default: "Applies to a new player."
            }
        return "\(descriptor.description) \(when)"
    }

    private func reload() {
        draft = descriptor.secret ? "" : store.value(for: descriptor.key)
    }

    private func apply() {
        store.set(draft, for: descriptor)
    }
}
