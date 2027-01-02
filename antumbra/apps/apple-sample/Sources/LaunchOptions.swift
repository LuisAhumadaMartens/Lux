import Foundation

struct LaunchOptions: Equatable, Sendable {
    var streamID: String?
    var streamURL: String?
    var autoplay = false
    var loop = false
    var report = false
    var drawsThemeLayout = true
    var settings: [String: String] = [:]

    static let current = LaunchOptions(arguments: Array(ProcessInfo.processInfo.arguments.dropFirst()))

    init(arguments: [String]) {
        var remaining = arguments[...]
        while let argument = remaining.popFirst() {
            switch argument {
            case "-lux-stream": streamID = remaining.popFirst()
            case "-lux-url": streamURL = remaining.popFirst()
            case "-lux-autoplay": autoplay = true
            case "-lux-loop": loop = true
            case "-lux-report": report = true
            case "-lux-fallback-layout": drawsThemeLayout = false
            case "-lux-setting":
                let pair = remaining.popFirst()?.split(separator: "=", maxSplits: 1) ?? []
                if pair.count == 2 {
                    settings[String(pair[0])] = String(pair[1])
                }
            default: break
            }
        }
    }
}
