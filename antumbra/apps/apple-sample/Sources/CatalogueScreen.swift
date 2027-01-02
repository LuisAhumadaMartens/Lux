import SwiftUI

struct CatalogueScreen: View {
    let options: LaunchOptions
    let settings: SettingsStore
    let log: PlaybackLog

    private let entries: [CatalogueEntry]

    @State private var path: [CatalogueEntry] = []
    @State private var address = ""
    @State private var launched = false

    init(options: LaunchOptions, settings: SettingsStore, log: PlaybackLog) {
        self.options = options
        self.settings = settings
        self.log = log
        entries = Catalogue.entries(reporting: options.report)
    }

    var body: some View {
        NavigationStack(path: $path) {
            List {
                Section("Open a stream") {
                    TextField("https://", text: $address)
                        .textInputAutocapitalization(.never)
                        .autocorrectionDisabled()
                        .keyboardType(.URL)
                        .onSubmit(openAddress)
                        .accessibilityIdentifier("sample.address")
                    #if os(iOS)
                    PasteButton(payloadType: String.self) { strings in
                        address = strings.first ?? address
                    }
                    #endif
                    Button("Play address", action: openAddress)
                        .disabled(trimmedAddress.isEmpty)
                        .accessibilityIdentifier("sample.open")
                }
                Section("Conformance streams") {
                    ForEach(entries) { entry in
                        NavigationLink(value: entry) {
                            CatalogueRow(entry: entry)
                        }
                        .accessibilityIdentifier("sample.entry.\(entry.id)")
                    }
                }
            }
            .navigationTitle("Lux Sample")
            .toolbar {
                NavigationLink("Settings") {
                    SettingsScreen(store: settings)
                }
                .accessibilityIdentifier("sample.settings")
                NavigationLink("Log") {
                    LogScreen(log: log)
                }
                .accessibilityIdentifier("sample.log")
            }
            .navigationDestination(for: CatalogueEntry.self) { entry in
                PlayerScreen(entry: entry, options: options, settings: settings, log: log)
            }
            .onAppear(perform: openLaunchStream)
        }
    }

    private var trimmedAddress: String {
        address.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    private func openAddress() {
        guard !trimmedAddress.isEmpty else { return }
        path.append(.address(trimmedAddress))
    }

    private func openLaunchStream() {
        guard !launched else { return }
        launched = true
        if let url = options.streamURL {
            path = [.address(url)]
        } else if let id = options.streamID, let entry = entries.first(where: { $0.id == id }) {
            path = [entry]
        }
    }
}

struct CatalogueRow: View {
    let entry: CatalogueEntry

    var body: some View {
        VStack(alignment: .leading) {
            Text(entry.title)
            if !entry.tags.isEmpty {
                Text(entry.tags.joined(separator: " · "))
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            if !entry.attribution.isEmpty {
                Text(entry.attribution)
                    .font(.caption2)
                    .foregroundStyle(.secondary)
            }
        }
    }
}
