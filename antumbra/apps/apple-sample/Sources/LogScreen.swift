import SwiftUI

struct LogScreen: View {
    let log: PlaybackLog

    var body: some View {
        List {
            ForEach(Array(log.lines.enumerated()), id: \.offset) { _, line in
                Text(line)
                    .font(.caption.monospaced())
                    #if os(tvOS)
                    .focusable()
                    #endif
            }
        }
        .navigationTitle("Playback log")
        .toolbar {
            #if os(iOS)
            ShareLink(item: log.text)
                .disabled(log.lines.isEmpty)
                .accessibilityIdentifier("sample.log.export")
            #endif
            Button("Clear", action: log.clear)
        }
    }
}
