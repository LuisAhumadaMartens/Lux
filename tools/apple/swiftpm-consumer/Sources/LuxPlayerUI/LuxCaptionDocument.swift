import Foundation

struct LuxCaptionDocument: Decodable, Equatable, Sendable {
    struct SafeArea: Decodable, Equatable, Sendable {
        let insetPercent: Double
    }

    struct Preferences: Decodable, Equatable, Sendable {
        var enabled: Bool?
        var fontFamily: String?
        var fontSizeScale: Double?
        var textColor: String?
        var textOpacity: Double?
        var backgroundColor: String?
        var backgroundOpacity: Double?
        var windowColor: String?
        var windowOpacity: Double?
        var edgeStyle: String?
        var positionOffsetPercent: Double?
    }

    struct Axis: Decodable, Equatable, Sendable {
        let from: String
        let anchor: String
        let unit: String
        let offset: Double
        let extent: Double?
    }

    struct Box: Decodable, Equatable, Sendable {
        let horizontal: Axis
        let vertical: Axis
    }

    struct Run: Decodable, Equatable, Sendable {
        let text: String
        let bold: Bool
        let italic: Bool
        let underline: Bool
        let fontFamily: String?
        let fontSize: Double
        let colour: String?
        let background: String?
    }

    struct Cue: Decodable, Equatable, Sendable {
        let track: Int
        let id: String
        let region: String?
        let writingMode: String
        let direction: String
        let textAlign: String
        let placement: String
        let box: Box
        let fadeInUs: Int64
        let lineHeight: Double
        let fontSizeBasisHeight: Double
        let runs: [Run]
        let ruby: String?

        var key: String { "\(track):\(id)" }
        var isVertical: Bool { writingMode == "vertical_rl" || writingMode == "vertical_lr" }
        var isFlow: Bool { placement == "flow" }
        var regionKey: String? { region.map { "\(track):\($0)" } }
    }

    struct RegionBackground: Decodable, Equatable, Sendable {
        let track: Int
        let region: String
        let x: Double
        let y: Double
        let width: Double
        let height: Double
        let colour: String

        var key: String { "\(track):\(region)" }
    }

    struct RegionFlow: Decodable, Equatable, Sendable {
        let track: Int
        let region: String
        let x: Double
        let y: Double
        let width: Double
        let height: Double
        let scroll: Bool

        var key: String { "\(track):\(region)" }
    }

    let version: UInt64
    let safeArea: SafeArea
    let avoidControls: Bool
    let preferences: Preferences
    let cues: [Cue]
    let regionBackgrounds: [RegionBackground]
    let regionFlows: [RegionFlow]

    static func decode(_ data: Data) throws -> LuxCaptionDocument {
        let decoder = JSONDecoder()
        decoder.keyDecodingStrategy = .convertFromSnakeCase
        return try decoder.decode(LuxCaptionDocument.self, from: data)
    }
}
