import LuxConsumer
import XCTest

@MainActor
private struct AppLayerRoundTrip: LuxSettingVisitor {
    let player: LuxPlayer
    var names: Set<String> = []

    mutating func visit<Value: Sendable & Equatable>(_ key: LuxSettingKey<Value>) throws {
        let value = try player.setting(for: key)
        try player.setAppSetting(value, for: key)
        XCTAssertEqual(try player.setting(for: key), value, key.name)
        names.insert(key.name)
    }
}

final class LuxSettingsTests: XCTestCase {
    @MainActor
    func testEveryGeneratedKeyReadsAndWritesThroughThePlayer() throws {
        var visitor = AppLayerRoundTrip(player: try LuxPlayer())

        try visitEveryLuxSetting(&visitor)

        XCTAssertEqual(visitor.names.count, luxSettingCount)
    }

    @MainActor
    func testTypedValuesFollowTheAppAndUserLayers() throws {
        let player = try LuxPlayer()
        let key = LuxSettings.textFontSizePercent

        try player.setAppSetting(150, for: key)
        XCTAssertEqual(try player.setting(for: key), 150)
        try player.setSetting(200, for: key)
        XCTAssertEqual(try player.setting(for: key), 200)
        XCTAssertEqual(try player.setting(for: key.name), "200")
        try player.resetUserSetting(for: key)
        XCTAssertEqual(try player.setting(for: key), 150)
    }

    @MainActor
    func testEveryValueTypeIsWrittenInTheFormTheEngineReads() throws {
        let player = try LuxPlayer()

        try player.setSetting(false, for: LuxSettings.uiPipEnabled)
        try player.setSetting(2.5, for: LuxSettings.playbackRateMax)
        try player.setSetting("#1a2B3c", for: LuxSettings.textTextColour)
        try player.setSetting(["es", "en-GB"], for: LuxSettings.tracksAudioPreferredLanguages)
        try player.setSetting(.ambient, for: LuxSettings.audioSessionCategory)

        XCTAssertEqual(try player.setting(for: "ui.pip.enabled"), "false")
        XCTAssertEqual(try player.setting(for: "playback.rate.max"), "2.5")
        XCTAssertEqual(try player.setting(for: "text.text_colour"), "#1a2B3c")
        XCTAssertEqual(try player.setting(for: "tracks.audio.preferred_languages"), "es,en-GB")
        XCTAssertEqual(try player.setting(for: "audio.session.category"), "ambient")
        XCTAssertEqual(try player.setting(for: LuxSettings.tracksAudioPreferredLanguages), ["es", "en-GB"])
        XCTAssertEqual(try player.setting(for: LuxSettings.audioSessionCategory), .ambient)

        try player.setSetting([], for: LuxSettings.tracksAudioPreferredLanguages)
        XCTAssertEqual(try player.setting(for: LuxSettings.tracksAudioPreferredLanguages), [])
    }

    @MainActor
    func testRejectedValuesThrowTheSettingAndItsAllowedValues() throws {
        let player = try LuxPlayer()
        let size = LuxSettings.textFontSizePercent
        let before = try player.setting(for: size)

        XCTAssertThrowsError(try player.setSetting(10, for: size)) {
            XCTAssertEqual($0 as? LuxSettingError, LuxSettingError(key: size.name, allowedValues: size.allowedValues))
        }
        XCTAssertThrowsError(try player.setAppSetting("red", for: LuxSettings.textTextColour)) {
            XCTAssertEqual(($0 as? LuxSettingError)?.allowedValues, "a colour in #RRGGBB form")
        }
        XCTAssertThrowsError(try player.setSetting(.nan, for: LuxSettings.playbackRateMax)) {
            XCTAssertEqual(($0 as? LuxSettingError)?.key, "playback.rate.max")
        }
        XCTAssertEqual(try player.setting(for: size), before)
    }

    @MainActor
    func testListElementsThatCannotBeEncodedAreRejected() throws {
        let player = try LuxPlayer()
        let key = LuxSettings.tracksAudioPreferredLanguages

        for value in [["en,fr"], [""], ["en", ""]] {
            XCTAssertThrowsError(try player.setSetting(value, for: key), "\(value)") {
                XCTAssertEqual(($0 as? LuxSettingError)?.key, key.name)
            }
        }
        XCTAssertEqual(try player.setting(for: key), [])
    }

    @MainActor
    func testClosedPlayerReportsTheHandleNotTheSetting() throws {
        let player = try LuxPlayer()
        try player.close()

        XCTAssertThrowsError(try player.setSetting(true, for: LuxSettings.uiPipEnabled)) {
            XCTAssertEqual($0 as? LuxError, .invalidHandle)
        }
        XCTAssertThrowsError(try player.setting(for: LuxSettings.uiPipEnabled)) {
            XCTAssertEqual($0 as? LuxError, .invalidHandle)
        }
    }
}
