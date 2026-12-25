import Foundation
import Observation

@MainActor
@Observable
final class PlaybackLog {
    static let limit = 500

    private(set) var lines: [String] = []

    func add(_ message: String) {
        lines.append("\(Date.now.formatted(.iso8601.time(includingFractionalSeconds: true))) \(message)")
        if lines.count > Self.limit {
            lines.removeFirst(lines.count - Self.limit)
        }
    }

    func clear() {
        lines.removeAll()
    }

    var text: String {
        lines.joined(separator: "\n")
    }
}
