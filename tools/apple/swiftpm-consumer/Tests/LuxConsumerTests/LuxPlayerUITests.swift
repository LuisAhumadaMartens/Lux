import LuxConsumer
import LuxPlayerUI
import SwiftUI
import XCTest

final class LuxUIMessagesTests: XCTestCase {
    private func messages(_ identifier: String) -> LuxUIMessages {
        LuxUIMessages(locale: Locale(identifier: identifier))
    }

    func testEnglishPluralChoosesBetweenOneAndOther() {
        let english = messages("en")
        XCTAssertEqual(english.string(for: "ad.countdown", args: ["seconds": .integer(1)]), "Skip in 1 second")
        XCTAssertEqual(english.string(for: "ad.countdown", args: ["seconds": .integer(5)]), "Skip in 5 seconds")
        XCTAssertEqual(english.string(for: "ad.countdown", args: ["seconds": .integer(0)]), "Skip in 0 seconds")
    }

    func testRussianPluralUsesFourCategories() {
        let russian = messages("ru")
        XCTAssertEqual(
            russian.string(for: "ad.countdown", args: ["seconds": .integer(1)]), "Пропустить через 1 секунду")
        XCTAssertEqual(
            russian.string(for: "ad.countdown", args: ["seconds": .integer(3)]), "Пропустить через 3 секунды")
        XCTAssertEqual(
            russian.string(for: "ad.countdown", args: ["seconds": .integer(5)]), "Пропустить через 5 секунд")
        XCTAssertEqual(
            russian.string(for: "ad.countdown", args: ["seconds": .integer(11)]), "Пропустить через 11 секунд")
        XCTAssertEqual(
            russian.string(for: "ad.countdown", args: ["seconds": .integer(21)]), "Пропустить через 21 секунду")
        XCTAssertEqual(
            russian.string(for: "ad.countdown", args: ["seconds": .number(1.5)]), "Пропустить через 1.5 секунды")
    }

    func testSelectFallsBackToOther() {
        let english = messages("en")
        XCTAssertEqual(
            english.string(for: "error.message", args: ["category": .string("network"), "code": .integer(12)]),
            "Network error 12.")
        XCTAssertEqual(
            english.string(for: "error.message", args: ["category": .string("unheard"), "code": .integer(7)]),
            "Playback stopped. Error 7.")
        XCTAssertEqual(english.string(for: "error.message", args: ["code": .integer(7)]), "Playback stopped. Error 7.")
    }

    func testPlainArgumentsAreSubstituted() {
        XCTAssertEqual(
            messages("en").string(for: "ad.pod_position", args: ["index": .integer(2), "count": .integer(3)]),
            "Ad 2 of 3")
        XCTAssertEqual(messages("en").string(for: "ad.pod_position"), "Ad  of ")
    }

    func testUnknownKeysAndLocalesFallBack() {
        XCTAssertEqual(messages("en").string(for: "no.such.key"), "no.such.key")
        XCTAssertEqual(messages("de").string(for: "control.play"), "Play")
        XCTAssertEqual(messages("de").language, "en")
        XCTAssertEqual(messages("ru").string(for: "control.play"), "Воспроизвести")
    }

    func testPseudoLocaleAndDirection() {
        XCTAssertTrue(messages("en-XA").string(for: "control.play").hasPrefix("["))
        XCTAssertFalse(messages("en").isRightToLeft)
        XCTAssertTrue(messages("ar-XB").isRightToLeft)
    }

    func testTextValueUsesItsKeyAndArguments() {
        let text = LuxUIText(key: "ad.pod_position", args: ["index": .integer(1), "count": .integer(4)])
        XCTAssertEqual(messages("en").string(for: text), "Ad 1 of 4")
    }
}

final class LuxUIViewModelTests: XCTestCase {
    private func decode<T: Decodable>(_ type: T.Type, _ json: String) throws -> T {
        try JSONDecoder().decode(type, from: Data(json.utf8))
    }

    func testSeekBarExtrapolatesThePlayheadAndClampsToTheDuration() throws {
        let seek = try decode(
            LuxUISeekBar.self,
            """
            {"version":3,"playhead":{"position_us":10000000,"rate":2.0,"anchor_us":1000},
             "duration_us":60000000,"duration_known":true,"live":false,"at_live_edge":false,
             "window_us":[0,60000000],"buffered_us":[[0,30000000]],"ad_markers":[],"scrub":null}
            """)
        XCTAssertEqual(seek.positionMicroseconds(at: 1000), 10_000_000)
        XCTAssertEqual(seek.positionMicroseconds(at: 1_001_000), 12_000_000)
        XCTAssertEqual(seek.positionMicroseconds(at: 900_000_000), 60_000_000)
        XCTAssertEqual(seek.positionMicroseconds(at: 0), 10_000_000)
        XCTAssertEqual(seek.fraction, 10.0 / 60.0, accuracy: 1e-9)
        XCTAssertEqual(seek.bufferedMicroseconds, [[0, 30_000_000]])
    }

    func testScrubOverridesThePlayhead() throws {
        let seek = try decode(
            LuxUISeekBar.self,
            """
            {"version":4,"playhead":{"position_us":0,"rate":1.0,"anchor_us":0},
             "duration_us":100,"duration_known":true,"live":false,"at_live_edge":false,
             "window_us":[0,100],"buffered_us":[],"ad_markers":[],
             "scrub":{"fraction":0.5,"position_us":50}}
            """)
        XCTAssertEqual(seek.positionMicroseconds(at: 999), 50)
        XCTAssertEqual(seek.fraction, 0.5, accuracy: 1e-9)
    }

    func testUnknownDurationGivesAZeroFraction() throws {
        let seek = try decode(
            LuxUISeekBar.self,
            """
            {"version":1,"playhead":{"position_us":5,"rate":1.0,"anchor_us":0},
             "duration_us":0,"duration_known":false,"live":true,"at_live_edge":true,
             "window_us":[0,10],"buffered_us":[],"ad_markers":[],"scrub":null}
            """)
        XCTAssertEqual(seek.fraction, 0)
        XCTAssertTrue(seek.live)
    }

    func testMenuNavigationFollowsThePath() throws {
        let menu = try decode(
            LuxUIMenu.self,
            """
            {"version":1,"open":true,"path":[1],"highlighted":0,
             "root":{"id":"root","label_key":"control.settings","kind":"submenu","selected":false,"children":[
               {"id":"a","label_key":"menu.audio","kind":"submenu","selected":false,"children":[]},
               {"id":"q","label_key":"menu.quality","kind":"submenu","selected":false,"children":[
                 {"id":"q.auto","label_key":"menu.quality.auto","kind":"choice","selected":true,"children":[]}]}]}}
            """)
        XCTAssertEqual(menu.currentLevel?.id, "q")
        XCTAssertEqual(menu.currentLevel?.children.first?.selected, true)
        let outside = LuxUIMenu(version: 1, open: true, path: [9], highlighted: 0, root: menu.root)
        XCTAssertNil(outside.currentLevel)
    }

    func testTextArgumentsDecodeEachJSONType() throws {
        let text = try decode(
            LuxUIText.self, #"{"key":"k","args":{"a":3,"b":1.5,"c":"x"}}"#)
        XCTAssertEqual(text.args["a"], .integer(3))
        XCTAssertEqual(text.args["b"], .number(1.5))
        XCTAssertEqual(text.args["c"], .string("x"))
    }

    func testModesDecodeAdAndPictureInPictureState() throws {
        let modes = try decode(
            LuxUIModes.self,
            """
            {"version":2,"phase":"playing","spinner":false,"error":{"code":4001,"retryable":true},
             "chrome_visible":true,
             "ad":{"active":true,"owner":"ui","skip":"waiting","phase":"playing","provider_owns_skip":false,
                   "show_countdown":true,"show_pod_position":true,"countdown_seconds":4,"pod_index":1,"pod_size":2},
             "presentation":"fullscreen",
             "pip":{"suspended":false,"held":true,"restore":"inline","captions_mirrored":true},
             "layout":"tv","rtl":true}
            """)
        XCTAssertEqual(modes.error?.code, 4001)
        XCTAssertEqual(modes.error?.retryable, true)
        XCTAssertTrue(modes.ad.active)
        XCTAssertEqual(modes.ad.countdownSeconds, 4)
        XCTAssertTrue(modes.pip.held)
        XCTAssertTrue(modes.rtl)
    }
}

final class LuxUIModelTests: XCTestCase {
    @MainActor
    private func makeModel() throws -> (LuxPlayer, LuxUI, LuxUIModel) {
        let player = try LuxPlayer()
        let ui = try LuxUI(player: player, layout: .mobile)
        let model = LuxUIModel(ui: ui, messages: LuxUIMessages(locale: Locale(identifier: "en")))
        return (player, ui, model)
    }

    @MainActor
    func testTheModelLoadsEverySectionOnCreation() throws {
        let (player, _, model) = try makeModel()
        XCTAssertFalse(model.viewModel.controls.items.isEmpty)
        XCTAssertNotNil(model.viewModel.control(named: "play_pause"))
        XCTAssertEqual(model.viewModel.modes.layout, "mobile")
        XCTAssertGreaterThan(model.viewModel.controls.version, 0)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testIntentsReachTheMachineAndEffectsReachTheHandler() throws {
        let (player, _, model) = try makeModel()
        var received: [LuxUIEffect] = []
        model.effectHandler = { received.append($0) }
        model.send(.toggleFullscreen)
        XCTAssertEqual(received, [.requestPresentation(.fullscreen)])
        model.notifyPresentation(.fullscreen)
        XCTAssertEqual(model.viewModel.modes.presentation, "fullscreen")
        model.send(.toggleFullscreen)
        XCTAssertEqual(received.last, .requestPresentation(.inline))
        XCTAssertNil(model.failure)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testSectionsAreReloadedWhenTheyChange() throws {
        let (player, _, model) = try makeModel()
        let before = model.viewModel.menu.version
        model.send(.openMenu)
        XCTAssertTrue(model.viewModel.menu.open)
        XCTAssertGreaterThan(model.viewModel.menu.version, before)
        model.send(.menuBack)
        XCTAssertFalse(model.viewModel.menu.open)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testFailuresAreReportedWithoutCrashing() throws {
        let (player, ui, model) = try makeModel()
        ui.close()
        model.send(.play)
        XCTAssertEqual(model.failure, .invalidHandle)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testKeysReportWhetherTheMachineHandledThem() throws {
        let (player, _, model) = try makeModel()
        XCTAssertFalse(model.sendKey("NoSuchKey"))
        withExtendedLifetime(player) {}
    }
}

final class LuxUIRenderingTests: XCTestCase {
    @MainActor
    private func render<Content: View>(_ content: Content, size: CGSize) throws -> UIImage {
        let renderer = ImageRenderer(
            content: content.frame(width: size.width, height: size.height).background(Color.gray))
        renderer.scale = 1
        return try XCTUnwrap(renderer.uiImage)
    }

    private func distinctColours(_ image: UIImage) -> Int {
        guard let cgImage = image.cgImage else { return 0 }
        let width = cgImage.width
        let height = cgImage.height
        var pixels = [UInt8](repeating: 0, count: width * height * 4)
        let context = CGContext(
            data: &pixels, width: width, height: height, bitsPerComponent: 8, bytesPerRow: width * 4,
            space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)
        context?.draw(cgImage, in: CGRect(x: 0, y: 0, width: width, height: height))
        var colours = Set<UInt32>()
        for index in stride(from: 0, to: pixels.count, by: 4) {
            colours.insert(
                UInt32(pixels[index]) << 16 | UInt32(pixels[index + 1]) << 8 | UInt32(pixels[index + 2]))
        }
        return colours.count
    }

    @MainActor
    private func controls() throws -> (LuxPlayer, LuxUIModel) {
        let player = try LuxPlayer()
        let ui = try LuxUI(player: player, layout: .mobile)
        return (player, LuxUIModel(ui: ui, messages: LuxUIMessages(locale: Locale(identifier: "en"))))
    }

    @MainActor
    func testPanelsFollowTheAppearanceWhileTheChromeStaysOnItsScrim() throws {
        let (player, model) = try controls()
        let chromeLight = try render(
            LuxPlayerControls(model: model).environment(\.colorScheme, .light), size: CGSize(width: 390, height: 220))
        let chromeDark = try render(
            LuxPlayerControls(model: model).environment(\.colorScheme, .dark), size: CGSize(width: 390, height: 220))
        XCTAssertEqual(chromeLight.pngData(), chromeDark.pngData())
        model.send(.openMenu)
        let light = try render(
            LuxPlayerControls(model: model).environment(\.colorScheme, .light), size: CGSize(width: 390, height: 220))
        let dark = try render(
            LuxPlayerControls(model: model).environment(\.colorScheme, .dark), size: CGSize(width: 390, height: 220))
        XCTAssertGreaterThan(distinctColours(light), 2)
        XCTAssertGreaterThan(distinctColours(dark), 2)
        XCTAssertNotEqual(light.pngData(), dark.pngData())
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testTheOverlayLaysOutAtTheLargestAccessibilityTextSize() throws {
        let (player, model) = try controls()
        let image = try render(
            LuxPlayerControls(model: model).dynamicTypeSize(.accessibility5),
            size: CGSize(width: 390, height: 400))
        XCTAssertGreaterThan(distinctColours(image), 2)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testTheMenuAndRightToLeftLayoutRender() throws {
        let (player, model) = try controls()
        model.send(.openMenu)
        XCTAssertTrue(model.viewModel.menu.open)
        let image = try render(
            LuxPlayerControls(model: model).environment(\.layoutDirection, .rightToLeft),
            size: CGSize(width: 390, height: 400))
        XCTAssertGreaterThan(distinctColours(image), 2)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testATokenOverrideRestylesTheOverlay() throws {
        let (player, model) = try controls()
        var overrides = DesignTokens.Overrides()
        overrides.lux_token_color_ssurface_sscrim = DesignTokens.Color(
            colorSpace: .srgb, components: DesignTokens.Rgb(red: 1, green: 0, blue: 0), alpha: 1,
            srgb: DesignTokens.Rgb(red: 1, green: 0, blue: 0))
        let base = try render(LuxPlayerControls(model: model), size: CGSize(width: 390, height: 220))
        let restyled = try render(
            LuxPlayerControls(model: model, overrides: overrides), size: CGSize(width: 390, height: 220))
        XCTAssertNotEqual(base.pngData(), restyled.pngData())
        withExtendedLifetime(player) {}
    }
}
