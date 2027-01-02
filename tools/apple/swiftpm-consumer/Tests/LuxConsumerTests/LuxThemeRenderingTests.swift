import AVFoundation
import LuxConsumer
@testable import LuxPlayerUI
import SwiftUI
import UIKit
import XCTest

private struct Pixel: Equatable {
    let red: Int
    let green: Int
    let blue: Int

    func isNear(_ other: Pixel, within tolerance: Int = 4) -> Bool {
        abs(red - other.red) <= tolerance && abs(green - other.green) <= tolerance
            && abs(blue - other.blue) <= tolerance
    }

    static let white = Pixel(red: 255, green: 255, blue: 255)
    static let black = Pixel(red: 0, green: 0, blue: 0)
}

@MainActor
private func pixel(_ image: UIImage, _ x: Int, _ y: Int) throws -> Pixel {
    let source = try XCTUnwrap(image.cgImage)
    let crop = try XCTUnwrap(source.cropping(to: CGRect(x: x, y: y, width: 1, height: 1)))
    var bytes = [UInt8](repeating: 0, count: 4)
    let space = try XCTUnwrap(CGColorSpace(name: CGColorSpace.sRGB))
    let context = try XCTUnwrap(
        CGContext(
            data: &bytes, width: 1, height: 1, bitsPerComponent: 8, bytesPerRow: 4, space: space,
            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue))
    context.draw(crop, in: CGRect(x: 0, y: 0, width: 1, height: 1))
    return Pixel(red: Int(bytes[0]), green: Int(bytes[1]), blue: Int(bytes[2]))
}

private struct ThemeDestination {
    let name: String
    let layout: LuxUILayout
    let density: DesignTokens.Density
    let size: CGSize

    @MainActor
    static var current: ThemeDestination {
        switch UIDevice.current.userInterfaceIdiom {
        case .tv:
            ThemeDestination(name: "tv", layout: .tv, density: .tv, size: CGSize(width: 960, height: 540))
        case .pad:
            ThemeDestination(name: "tablet", layout: .mobile, density: .tablet, size: CGSize(width: 820, height: 462))
        default:
            ThemeDestination(name: "phone", layout: .mobile, density: .phone, size: CGSize(width: 390, height: 320))
        }
    }

    var examples: [(theme: String, layout: String, expected: String)] {
        if layout == .tv {
            return [
                ("cat.lux.theme.daylight", "", "two_rows"),
                ("cat.lux.theme.comet", "", "inline"),
                ("cat.lux.theme.laser", "", "edge"),
            ]
        }
        return [
            ("cat.lux.theme.daylight", "", "two_rows"),
            ("cat.lux.theme.comet", "", "inline"),
            ("cat.lux.theme.laser", "", "edge"),
            ("cat.lux.theme.horizon", "split", "split"),
        ]
    }
}

@MainActor
private func themedModel(
    layout: LuxUILayout, settings: [String: String] = [:]
) throws -> (player: LuxPlayer, model: LuxUIModel) {
    let player = try LuxPlayer()
    for (key, value) in settings {
        try player.setSetting(value, for: key)
    }
    let ui = try LuxUI(player: player, layout: layout)
    return (player, LuxUIModel(ui: ui, messages: LuxUIMessages(locale: Locale(identifier: "en"))))
}

private func seekBarData(position: Int64, duration: Int64 = 600_000_000, buffered: Int64? = nil) -> Data {
    let ranges = buffered.map { "[[0,\($0)]]" } ?? "[]"
    return Data("""
        {"version":1,"playhead":{"position_us":\(position),"rate":0,"anchor_us":0},
         "duration_us":\(duration),"duration_known":true,"live":false,"at_live_edge":false,
         "window_us":[0,\(duration)],"buffered_us":\(ranges),"ad_markers":[],"scrub":null}
        """.utf8)
}

@MainActor
private func show(_ model: LuxUIModel, position: Int64) {
    model.apply(LuxUIFrame(changedSections: [.seekBar], nowMicroseconds: 0, versions: [])) { _ in
        seekBarData(position: position)
    }
}

@MainActor
private func image<Content: View>(_ content: Content, size: CGSize) throws -> UIImage {
    let renderer = ImageRenderer(content: content.frame(width: size.width, height: size.height))
    renderer.scale = 1
    return try XCTUnwrap(renderer.uiImage)
}

final class LuxThemeSectionTests: XCTestCase {
    @MainActor
    func testTheModelLoadsTheResolvedThemeAndItsLayout() throws {
        let (player, model) = try themedModel(layout: .mobile)
        let theme = model.viewModel.theme

        XCTAssertNotNil(theme.icons["play"])
        XCTAssertNotNil(theme.color(.colorTextPrimary))
        XCTAssertEqual(theme.surfaces["bar"]?.kind, "scrim")
        XCTAssertNotNil(theme.surfaces["bar"]?.fill)
        XCTAssertTrue(model.viewModel.layout.active)
        XCTAssertEqual(model.viewModel.layout.name, "two_rows")
        XCTAssertNotNil(model.viewModel.layout.region("bottom"))
        XCTAssertEqual(model.viewModel.size.ratio, CGFloat(16) / 9)
        XCTAssertEqual(model.viewModel.progress.timeMode, "elapsed_total")
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testARendererThatPlacesBySlotGetsNoLayout() throws {
        let player = try LuxPlayer()
        let ui = try LuxUI(player: player, layout: .mobile, drawsThemeLayout: false)
        let model = LuxUIModel(ui: ui)

        XCTAssertFalse(model.viewModel.layout.active)
        XCTAssertNotNil(model.viewModel.theme.icons["play"])
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testReportedGamutAndContextsRepublishTheTheme() throws {
        let (player, model) = try themedModel(layout: .mobile)
        XCTAssertEqual(model.viewModel.theme.color(.colorTextPrimary)?.space, "srgb")
        model.report(gamut: .displayP3)
        let dark = try XCTUnwrap(model.viewModel.theme.color(.colorTextPrimary))
        XCTAssertEqual(dark.space, "display-p3")

        model.report(contexts: LuxUIContexts(scheme: .light, density: .phone))
        XCTAssertEqual(model.viewModel.theme.color(.colorTextPrimary), dark)
        XCTAssertEqual(model.viewModel.theme.number(.playerCaptionsFont_size), 18)
        model.report(contexts: LuxUIContexts(scheme: .light, density: .tv))
        XCTAssertEqual(model.viewModel.theme.number(.playerCaptionsFont_size), 27)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testFitFollowsTheSettingsAndTheThemeDecidesTheFill() throws {
        let (player, model) = try themedModel(
            layout: .mobile, settings: ["ui.video.fit": "cover", "ui.video.fill.color": "#112233"])
        let backdrop = try XCTUnwrap(model.viewModel.theme.color(.playerVideoBackdrop))

        XCTAssertEqual(model.videoPresentation.fit, .cover)
        XCTAssertNotEqual(backdrop, LuxUIThemeColor(hex: "#112233"))
        XCTAssertEqual(model.videoPresentation.fill, backdrop)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testATokenReferenceFillResolvesThroughTheTheme() throws {
        let (player, model) = try themedModel(layout: .mobile)
        let backdrop = try XCTUnwrap(model.viewModel.theme.color(.playerVideoBackdrop))

        XCTAssertEqual(model.videoPresentation.fit, .contain)
        XCTAssertEqual(model.videoPresentation.fill, backdrop)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testTimeTextFollowsTheTimeModes() {
        let messages = LuxUIMessages(locale: Locale(identifier: "en"))
        let seek = LuxUISeekBar(
            version: 1, playhead: LuxUIPlayhead(positionMicroseconds: 15_000_000, rate: 0, anchorMicroseconds: 0),
            durationMicroseconds: 60_000_000, durationKnown: true, live: false, atLiveEdge: false,
            windowMicroseconds: [0, 60_000_000], bufferedMicroseconds: [], adMarkers: [], scrub: nil)
        func text(_ mode: String, _ side: LuxUITimeSide, combined: Bool = false) -> String {
            LuxUIClock.text(
                seekBar: seek, mode: mode, side: side, combined: combined, positionMicroseconds: 15_000_000,
                messages: messages)
        }

        XCTAssertEqual(text("elapsed_total", .primary), "0:15 / 1:00")
        XCTAssertEqual(text("elapsed_total", .secondary), "")
        XCTAssertEqual(text("elapsed_remaining", .primary), "0:15 / -0:45")
        XCTAssertEqual(text("split_total", .primary), "0:15")
        XCTAssertEqual(text("split_total", .secondary), "1:00")
        XCTAssertEqual(text("split_remaining", .secondary), "-0:45")
        XCTAssertEqual(text("split_remaining", .primary, combined: true), "0:15 / -0:45")
        XCTAssertEqual(text("remaining", .primary), "-0:45")
        XCTAssertEqual(LuxUIClock.format(3_723_000_000, withHours: true), "1:02:03")
    }

    func testALoneTimeItemShowsThePrimaryReadout() throws {
        func layout(_ items: [String]) throws -> LuxUIThemeLayout {
            let row = items.map { "{\"item\":\"\($0)\"}" }.joined(separator: ",")
            let json = """
                {"version":1,"active":true,"name":"custom","ad_band":[],
                "regions":[{"region":"bottom","surface":"band","rows":[[\(row)]]}]}
                """
            return try JSONDecoder().decode(LuxUIThemeLayout.self, from: Data(json.utf8))
        }
        let lone = try layout(["time_secondary"])
        XCTAssertTrue(lone.combinesTime)
        XCTAssertEqual(lone.timeSide(for: "time_secondary"), .primary)

        let split = try layout(["time_primary", "time_secondary"])
        XCTAssertFalse(split.combinesTime)
        XCTAssertEqual(split.timeSide(for: "time_primary"), .primary)
        XCTAssertEqual(split.timeSide(for: "time_secondary"), .secondary)
    }

    @MainActor
    func testTheReservedTimeFitsTheLongestReadout() {
        let messages = LuxUIMessages(locale: Locale(identifier: "en"))
        func reserved(_ mode: String, known: Bool = true, position: Int64 = 0) -> String {
            let seek = LuxUISeekBar(
                version: 1, playhead: LuxUIPlayhead(positionMicroseconds: 0, rate: 0, anchorMicroseconds: 0),
                durationMicroseconds: 1_200_000_000, durationKnown: known, live: false, atLiveEdge: false,
                windowMicroseconds: [0, 1_200_000_000], bufferedMicroseconds: [], adMarkers: [], scrub: nil)
            return LuxUIClock.widestText(
                seekBar: seek, mode: mode, side: .primary, combined: true, messages: messages,
                positionMicroseconds: position)
        }

        XCTAssertEqual(reserved("elapsed_total"), "00:00 / 00:00")
        XCTAssertEqual(reserved("elapsed_remaining"), "00:00 / -00:00")
        XCTAssertEqual(reserved("remaining"), "-00:00")
        XCTAssertEqual(reserved("elapsed_total", known: false, position: 600_000_000), "00:00 / 0:00")
    }

    @MainActor
    func testHostOverridesBeatTheResolvedTheme() throws {
        var resolved = LuxUIResolvedTheme()
        func token(_ json: String) throws -> LuxUIThemeToken {
            try JSONDecoder().decode(LuxUIThemeToken.self, from: Data(json.utf8))
        }
        resolved.tokens["opacity.disabled"] = try token(#"{"type":"number","value":0.25}"#)
        resolved.tokens["typography.font_family.ui"] = try token(#"{"type":"fontFamily","value":["inherit"]}"#)
        func theme(_ overrides: DesignTokens.Overrides) -> LuxUITheme {
            LuxUITheme(
                context: DesignTokens.Context(), overrides: overrides, resolved: resolved, inheritedFont: "Georgia")
        }
        var overrides = DesignTokens.Overrides()
        overrides.lux_token_opacity_sdisabled = 1
        overrides.lux_token_typography_sfont_ufamily_sui = ["system"]

        XCTAssertEqual(theme(DesignTokens.Overrides()).disabledOpacity, 0.25)
        XCTAssertEqual(theme(DesignTokens.Overrides()).fontFamily, "Georgia")
        XCTAssertEqual(theme(overrides).disabledOpacity, 1)
        XCTAssertNil(theme(overrides).fontFamily)
    }

    @MainActor
    func testTheTimeDisplayKeepsItsWidthWhileCounting() throws {
        let (player, model) = try themedModel(layout: .mobile)
        let theme = LuxUITheme(
            context: DesignTokens.Context(), overrides: DesignTokens.Overrides(), resolved: model.viewModel.theme,
            inheritedFont: "Georgia")
        XCTAssertNil(theme.fontFamily)
        func snapshot(position: Int64) throws -> UIImage {
            show(model, position: position)
            let renderer = ImageRenderer(
                content: LuxUITimeView(model: model, theme: theme, side: .primary, combined: true))
            renderer.scale = 2
            return try XCTUnwrap(renderer.uiImage)
        }

        let narrowDigits = try snapshot(position: 71_000_000)
        let wideDigits = try snapshot(position: 488_000_000)

        XCTAssertEqual(narrowDigits.size, wideDigits.size)
        XCTAssertNotEqual(narrowDigits.pngData(), wideDigits.pngData())
        for (name, picture) in [("time-1-11", narrowDigits), ("time-8-08", wideDigits)] {
            let attachment = XCTAttachment(image: picture)
            attachment.name = name
            attachment.lifetime = .keepAlways
            add(attachment)
        }
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testTheAspectRatioShapesThePlayer() throws {
        let (player, model) = try themedModel(layout: .mobile)
        let renderer = ImageRenderer(content: Color.red.luxPlayerAspectRatio(model))
        renderer.proposedSize = ProposedViewSize(width: 320, height: 480)
        renderer.scale = 1

        XCTAssertEqual(try XCTUnwrap(renderer.uiImage).size, CGSize(width: 320, height: 180))

        model.notifyPresentation(.fullscreen)
        XCTAssertNil(model.viewModel.size.ratio)
        XCTAssertEqual(try XCTUnwrap(renderer.uiImage).size.width, 320)
        withExtendedLifetime(player) {}
    }
}

final class LuxThemeSnapshotTests: XCTestCase {
    @MainActor
    func testTheDefaultThemeAndEachExampleLayoutRender() throws {
        let destination = ThemeDestination.current
        var pictures: [Data] = []
        for example in destination.examples {
            var settings = ["ui.theme.id": example.theme]
            if !example.layout.isEmpty {
                settings["ui.layout.mobile"] = example.layout
            }
            let (player, model) = try themedModel(layout: destination.layout, settings: settings)
            model.report(contexts: LuxUIContexts(density: destination.layout == .tv ? .tv : .phone))
            XCTAssertEqual(model.viewModel.layout.name, example.expected)
            show(model, position: 71_000_000)
            let picture = try image(
                ZStack {
                    LinearGradient(colors: [.indigo, .teal], startPoint: .topLeading, endPoint: .bottomTrailing)
                    LuxPlayerControls(model: model, density: destination.density, title: "Sintel")
                }
                .environment(\.colorScheme, .dark),
                size: destination.size)
            let data = try XCTUnwrap(picture.pngData())
            XCTAssertFalse(pictures.contains(data), example.expected)
            pictures.append(data)
            let attachment = XCTAttachment(data: data, uniformTypeIdentifier: "public.png")
            attachment.name = "\(destination.name)-theme-\(example.expected)"
            attachment.lifetime = .keepAlways
            add(attachment)
            withExtendedLifetime(player) {}
        }
    }
}

#if os(iOS)
final class LuxThemeGoldenTests: XCTestCase {
    private struct SharedState: Decodable {
        struct Frame: Decodable {
            let width: Int
            let height: Int
            let density: String
        }

        let durationSeconds: Int64
        let positionSeconds: Int64
        let bufferedSeconds: Int64
        let volumePercent: Double
        let caption: String
        let schemes: [String]
        let frames: [String: Frame]
    }

    private struct ThemeIndex: Decodable {
        struct Theme: Decodable {
            let id: String
            let path: String
            let schemes: [String]
        }

        let themes: [Theme]
    }

    private struct Raster {
        let width: Int
        let height: Int
        var bytes: [UInt8]

        init(_ image: UIImage) throws {
            let source = try XCTUnwrap(image.cgImage)
            width = source.width
            height = source.height
            bytes = [UInt8](repeating: 0, count: width * height * 4)
            let space = try XCTUnwrap(CGColorSpace(name: CGColorSpace.sRGB))
            let rowBytes = width * 4
            try bytes.withUnsafeMutableBytes { storage in
                let context = try XCTUnwrap(CGContext(
                    data: storage.baseAddress, width: source.width, height: source.height,
                    bitsPerComponent: 8, bytesPerRow: rowBytes, space: space,
                    bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue))
                context.draw(source, in: CGRect(x: 0, y: 0, width: source.width, height: source.height))
            }
        }

        func difference(from expected: Raster) throws -> (fraction: Double, image: UIImage) {
            guard width == expected.width, height == expected.height else {
                throw CocoaError(.fileReadCorruptFile)
            }
            var marked = bytes
            var count = 0
            for offset in stride(from: 0, to: bytes.count, by: 4) {
                let red = abs(Int(bytes[offset]) - Int(expected.bytes[offset]))
                let green = abs(Int(bytes[offset + 1]) - Int(expected.bytes[offset + 1]))
                let blue = abs(Int(bytes[offset + 2]) - Int(expected.bytes[offset + 2]))
                if max(red, green, blue) > 16 {
                    count += 1
                    marked[offset] = 255
                    marked[offset + 1] = 0
                    marked[offset + 2] = 255
                } else {
                    marked[offset] = bytes[offset] / 3
                    marked[offset + 1] = bytes[offset + 1] / 3
                    marked[offset + 2] = bytes[offset + 2] / 3
                }
            }
            let provider = try XCTUnwrap(CGDataProvider(data: Data(marked) as CFData))
            let space = try XCTUnwrap(CGColorSpace(name: CGColorSpace.sRGB))
            let result = try XCTUnwrap(CGImage(
                width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                space: space, bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
                provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent))
            return (Double(count) / Double(width * height), UIImage(cgImage: result))
        }
    }

    private let tolerance = 0.0015

    private func resource(_ name: String, extension suffix: String) throws -> URL {
        try XCTUnwrap(Bundle.module.url(forResource: name, withExtension: suffix), name)
    }

    private func attach(_ picture: UIImage, name: String) throws {
        let png = try XCTUnwrap(picture.pngData(), name)
        let attachment = XCTAttachment(data: png, uniformTypeIdentifier: "public.png")
        attachment.name = name
        attachment.lifetime = .keepAlways
        add(attachment)
    }

    @MainActor
    private func caption(_ text: String, size: CGSize, context: DesignTokens.Context) -> UIImage {
        let topInset: Double = 12
        let box = LuxCaptionDocument.Box(
            horizontal: .init(from: "start", anchor: "centre", unit: "percent", offset: 50, extent: 100),
            vertical: .init(from: "start", anchor: "start", unit: "percent",
                            offset: 100 * topInset / Double(size.height), extent: nil))
        let run = LuxCaptionDocument.Run(
            text: text, bold: false, italic: false, underline: false, fontFamily: nil,
            fontSize: 0, colour: nil, background: nil)
        let cue = LuxCaptionDocument.Cue(
            track: 0, id: "1", region: nil, writingMode: "horizontal", direction: "ltr",
            textAlign: "centre", placement: "positioned", box: box, fadeInUs: 0, lineHeight: 0,
            fontSizeBasisHeight: 0, runs: [run], ruby: nil)
        let captions = LuxCaptionOverlayView(context: context)
        captions.frame = CGRect(origin: .zero, size: size)
        captions.contentScaleFactor = 1
        captions.show(LuxCaptionDocument(
            version: 1, safeArea: .init(insetPercent: 0), avoidControls: true, preferences: .init(),
            cues: [cue], regionBackgrounds: [], regionFlows: []))
        captions.cueView(for: cue.key)?.contentScaleFactor = 1
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.preferredRange = .standard
        return UIGraphicsImageRenderer(size: size, format: format).image { output in
            captions.layer.render(in: output.cgContext)
        }
    }

    @MainActor
    func testOfficialThemeGoldens() throws {
        let decoder = JSONDecoder()
        decoder.keyDecodingStrategy = .convertFromSnakeCase
        let state = try decoder.decode(SharedState.self, from: Data(contentsOf: resource("golden_state", extension: "json")))
        let index = try decoder.decode(ThemeIndex.self, from: Data(contentsOf: resource("official_themes", extension: "json")))
        let update = ProcessInfo.processInfo.environment["LUX_UPDATE_THEME_GOLDENS"] == "1"
        let layouts: [(String, LuxUILayout, DesignTokens.Density, LuxUIContexts.Density)] = [
            ("desktop", .desktop, .desktop, .desktop),
            ("mobile", .mobile, .phone, .phone),
            ("tv", .tv, .tv, .tv),
        ]
        XCTAssertEqual(Set(state.frames.keys), Set(layouts.map { $0.0 }))
        XCTAssertFalse(index.themes.isEmpty)
        XCTAssertEqual(Set(state.schemes), ["dark", "light"])
        var changed = Set<String>()
        var expectedChanges = Set<String>()
        for (name, layout, density, contextDensity) in layouts {
            let frame = try XCTUnwrap(state.frames[name])
            XCTAssertEqual(frame.density, density.rawValue)
            let size = CGSize(width: frame.width, height: frame.height)
            for schemeName in state.schemes {
                let scheme: ColorScheme = schemeName == "dark" ? .dark : .light
                let context = LuxUITheme.context(
                    colorScheme: scheme, contrast: .standard, reduceMotion: false, density: density)
                let subtitles = caption(state.caption, size: size, context: context)
                for entry in index.themes where entry.schemes.contains(schemeName) {
                    let key = "theme_\(entry.path)_\(name)_\(schemeName)"
                    let player = try LuxPlayer()
                    try player.setSetting(entry.id, for: "ui.theme.id")
                    try player.setVolume(state.volumePercent / 100)
                    let ui = try LuxUI(player: player, layout: layout)
                    let model = LuxUIModel(ui: ui, messages: LuxUIMessages(locale: Locale(identifier: "en")))
                    model.report(contexts: LuxUIContexts(
                        scheme: scheme == .dark ? .dark : .light, density: contextDensity))
                    model.send(.showControls)
                    let paused = LuxUIFrame(changedSections: [.controls, .modes, .seekBar],
                                            nowMicroseconds: 0, versions: [])
                    model.apply(paused) { section in
                        if section == .seekBar {
                            return seekBarData(position: state.positionSeconds * 1_000_000,
                                               duration: state.durationSeconds * 1_000_000,
                                               buffered: state.bufferedSeconds * 1_000_000)
                        }
                        let projected = try ui.sectionJSON(section)
                        var object = try XCTUnwrap(JSONSerialization.jsonObject(with: projected) as? [String: Any])
                        if section == .controls {
                            var controls = try XCTUnwrap(object["items"] as? [[String: Any]])
                            let play = try XCTUnwrap(controls.firstIndex { $0["name"] as? String == "play_pause" })
                            controls[play]["enabled"] = true
                            object["items"] = controls
                        } else {
                            object["phase"] = "paused"
                        }
                        return try JSONSerialization.data(withJSONObject: object)
                    }
                    XCTAssertTrue(model.viewModel.layout.active, key)
                    XCTAssertTrue(model.viewModel.modes.chromeVisible, key)
                    XCTAssertEqual(model.viewModel.seekBar.fraction, 0.5, key)
                    XCTAssertEqual(model.viewModel.control(named: "play_pause")?.enabled, true, key)
                    XCTAssertEqual(model.viewModel.modes.phase, "paused", key)
                    XCTAssertNotNil(model.viewModel.theme.color(.colorAccentPlayed), key)

                    func render(overrides: DesignTokens.Overrides = .init()) throws -> UIImage {
                        try image(
                            ZStack {
                                Color(red: 95.0 / 255, green: 115.0 / 255, blue: 133.0 / 255)
                                Image(uiImage: subtitles)
                                LuxPlayerControls(model: model, density: density, overrides: overrides)
                            }
                            .environment(\.colorScheme, scheme)
                            .environment(\.dynamicTypeSize, .large)
                            .environment(\.locale, Locale(identifier: "en")),
                            size: size)
                    }

                    let actual = try render()
                    let raster = try Raster(actual)
                    if update {
                        try attach(actual, name: key)
                    } else {
                        let reference = try resource(key, extension: "png")
                        let expected = try XCTUnwrap(UIImage(contentsOfFile: reference.path), key)
                        let expectedRaster = try Raster(expected)
                        if raster.width != expectedRaster.width || raster.height != expectedRaster.height {
                            try attach(actual, name: "\(key)-actual")
                            XCTFail("\(key) has different dimensions")
                        } else {
                            let diff = try raster.difference(from: expectedRaster)
                            if diff.fraction > tolerance {
                                try attach(actual, name: "\(key)-actual")
                                try attach(diff.image, name: "\(key)-diff")
                                XCTFail("\(key) differs in \(diff.fraction * 100)% of pixels")
                            }
                        }
                    }

                    var overrides = DesignTokens.Overrides()
                    if entry.path == "comet" && scheme == .dark {
                        let magenta = DesignTokens.Rgb(red: 1, green: 0, blue: 1)
                        overrides.lux_token_color_saccent_splayed = .init(
                            colorSpace: .srgb, components: magenta, alpha: 1, srgb: magenta)
                        expectedChanges.insert(key)
                    }
                    let altered = try Raster(render(overrides: overrides))
                    if try altered.difference(from: raster).fraction > tolerance {
                        changed.insert(key)
                    }
                    withExtendedLifetime(player) {}
                }
            }
        }
        XCTAssertEqual(expectedChanges.count, layouts.count)
        XCTAssertEqual(changed, expectedChanges)
    }
}
#endif

final class LuxThemeDrawingTests: XCTestCase {
    @MainActor
    private func paint(
        _ nodes: String, theme: LuxUIResolvedTheme = LuxUIResolvedTheme(),
        overrides: DesignTokens.Overrides = DesignTokens.Overrides()
    ) throws -> UIImage {
        let drawing = try JSONDecoder().decode(
            LuxUIThemeDrawing.self, from: Data(#"{"view_box":[0,0,10,10],"nodes":[\#(nodes)]}"#.utf8))
        let white = CGColor(srgbRed: 1, green: 1, blue: 1, alpha: 1)
        return try image(
            LuxUIThemeDrawingView(drawing: drawing, currentColor: white, tokens: theme, overrides: overrides)
                .background(Color.black),
            size: CGSize(width: 100, height: 100))
    }

    private func square(_ low: Int, _ high: Int) -> String {
        "[\"M\",\(low),\(low)],[\"L\",\(high),\(low)],[\"L\",\(high),\(high)],[\"L\",\(low),\(high)],[\"Z\"]"
    }

    private func shape(_ commands: String, _ attributes: String = "") -> String {
        "{\"element\":\"path\",\"parent\":null,\"attributes\":{\(attributes)},\"commands\":[\(commands)]}"
    }

    @MainActor
    func testFillsFollowTheirRule() throws {
        let commands = "\(square(1, 9)),\(square(3, 7))"

        let solid = try paint(shape(commands))
        let holed = try paint(shape(commands, "\"fill-rule\":\"evenodd\""))

        XCTAssertTrue(try pixel(solid, 50, 50).isNear(.white))
        XCTAssertTrue(try pixel(holed, 50, 50).isNear(.black))
        XCTAssertTrue(try pixel(holed, 20, 50).isNear(.white))
        XCTAssertTrue(try pixel(holed, 2, 2).isNear(.black))
    }

    @MainActor
    func testStrokesUseTheirWidth() throws {
        let picture = try paint(shape(square(2, 8), "\"fill\":\"none\",\"stroke\":\"currentColor\",\"stroke-width\":\"2\""))

        XCTAssertTrue(try pixel(picture, 20, 50).isNear(.white))
        XCTAssertTrue(try pixel(picture, 50, 50).isNear(.black))
    }

    @MainActor
    func testATokenPaintReplacesTheCurrentColour() throws {
        var theme = LuxUIResolvedTheme()
        theme.tokens["color.accent.played"] = try JSONDecoder().decode(
            LuxUIThemeToken.self,
            from: Data(#"{"type":"color","value":{"space":"srgb","red":1,"green":0,"blue":0,"alpha":1}}"#.utf8))

        let picture = try paint(shape(square(1, 9), "\"data-token\":\"color.accent.played\""), theme: theme)

        XCTAssertTrue(try pixel(picture, 50, 50).isNear(Pixel(red: 255, green: 0, blue: 0), within: 16))
    }

    @MainActor
    func testAHostOverrideReplacesATokenPaint() throws {
        var theme = LuxUIResolvedTheme()
        theme.tokens["color.accent.played"] = try JSONDecoder().decode(
            LuxUIThemeToken.self,
            from: Data(#"{"type":"color","value":{"space":"srgb","red":1,"green":0,"blue":0,"alpha":1}}"#.utf8))
        let green = DesignTokens.Rgb(red: 0, green: 1, blue: 0)
        var overrides = DesignTokens.Overrides()
        overrides.lux_token_color_saccent_splayed = DesignTokens.Color(
            colorSpace: .srgb, components: green, alpha: 1, srgb: green)
        let token = "\"data-token\":\"color.accent.played\""
        let gradient = """
            {"element":"linearGradient","parent":null,"attributes":{"id":"fill"}},
            {"element":"stop","parent":0,"attributes":{"offset":"0",\(token)}},
            {"element":"stop","parent":0,"attributes":{"offset":"1",\(token)}}
            """

        for nodes in [shape(square(1, 9), token), "\(gradient),\(shape(square(1, 9), "\"fill\":\"url(#fill)\""))"] {
            let picture = try paint(nodes, theme: theme, overrides: overrides)

            XCTAssertTrue(try pixel(picture, 50, 50).isNear(Pixel(red: 0, green: 255, blue: 0), within: 16), nodes)
        }
    }

    func testEveryColourTokenNamesAnOverride() {
        let properties = Set(Mirror(reflecting: DesignTokens.Overrides()).children.compactMap(\.label))

        for entry in DesignTokens.Tokens().entries {
            guard case .color = entry.value else { continue }
            XCTAssertTrue(properties.contains(DesignTokens.Overrides.propertyName(forToken: entry.name)), entry.name)
        }
    }

    @MainActor
    func testShortRadialGradientsRepeatAcrossTheWholeShape() throws {
        for method in ["repeat", "reflect"] {
            let gradient = """
                {"element":"radialGradient","parent":null,"attributes":{"id":"rings","cx":"0","cy":"0.5","r":"0.05","spreadMethod":"\(method)"}},
                {"element":"stop","parent":0,"attributes":{"offset":"0","stop-opacity":"0","stop-color":"currentColor"}},
                {"element":"stop","parent":0,"attributes":{"offset":"1","stop-color":"currentColor"}}
                """

            let picture = try paint("\(gradient),\(shape(square(0, 10), "\"fill\":\"url(#rings)\""))")

            for (near, far) in [(1, 61), (3, 63), (1, 81), (3, 83)] {
                let expected = try pixel(picture, near, 50).red
                XCTAssertEqual(try pixel(picture, far, 50).red, expected, accuracy: 24, "\(method) \(far)")
            }
            XCTAssertGreaterThan(abs(try pixel(picture, 83, 50).red - (try pixel(picture, 81, 50).red)), 60, method)
        }
    }

    @MainActor
    func testShortRadialGradientsWithManyStopsReachTheFarEdge() throws {
        for method in ["repeat", "reflect"] {
            let stops = (0..<400)
                .map { index in
                    let level = Double(index) / 399
                    return """
                        {"element":"stop","parent":0,"attributes":{"offset":"\(level)","stop-opacity":"\(level)","stop-color":"currentColor"}}
                        """
                }
                .joined(separator: ",")
            let gradient = """
                {"element":"radialGradient","parent":null,"attributes":{"id":"rings","cx":"0","cy":"0.5","r":"0.05","spreadMethod":"\(method)"}},
                \(stops)
                """

            let picture = try paint("\(gradient),\(shape(square(0, 10), "\"fill\":\"url(#rings)\""))")

            for (near, far) in [(1, 61), (3, 63), (1, 81), (3, 83)] {
                let expected = try pixel(picture, near, 50).red
                XCTAssertEqual(try pixel(picture, far, 50).red, expected, accuracy: 24, "\(method) \(far)")
            }
        }
    }

    @MainActor
    func testLinearGradientsRunAcrossTheShape() throws {
        let gradient = """
            {"element":"linearGradient","parent":null,"attributes":{"id":"fade"}},
            {"element":"stop","parent":0,"attributes":{"offset":"0","stop-opacity":"0","stop-color":"currentColor"}},
            {"element":"stop","parent":0,"attributes":{"offset":"1","stop-color":"currentColor"}}
            """

        let picture = try paint("\(gradient),\(shape(square(0, 10), "\"fill\":\"url(#fade)\""))")

        XCTAssertLessThan(try pixel(picture, 5, 50).red, 40)
        XCTAssertGreaterThan(try pixel(picture, 95, 50).red, 215)
        XCTAssertEqual(try pixel(picture, 50, 10).red, try pixel(picture, 50, 90).red)
    }

    @MainActor
    func testRepeatingGradientsCoverTheShapeWithAShortAxis() throws {
        for method in ["repeat", "reflect"] {
            let gradient = """
                {"element":"linearGradient","parent":null,"attributes":{"id":"bands","x2":"0.1","spreadMethod":"\(method)"}},
                {"element":"stop","parent":0,"attributes":{"offset":"0","stop-opacity":"0","stop-color":"currentColor"}},
                {"element":"stop","parent":0,"attributes":{"offset":"1","stop-color":"currentColor"}}
                """

            let picture = try paint("\(gradient),\(shape(square(0, 10), "\"fill\":\"url(#bands)\""))")

            for (near, far) in [(2, 62), (7, 67), (2, 82), (7, 87)] {
                let expected = try pixel(picture, near, 50).red
                XCTAssertEqual(try pixel(picture, far, 50).red, expected, accuracy: 24, "\(method) \(far)")
            }
            XCTAssertGreaterThan(try pixel(picture, 87, 50).red - (try pixel(picture, 82, 50).red), 60, method)
        }
    }

    @MainActor
    func testAClipChildIsCutByItsOwnClip() throws {
        let clips = """
            {"element":"clipPath","parent":null,"attributes":{"id":"half"}},
            {"element":"path","parent":0,"attributes":{},"commands":[\(square(0, 5))]},
            {"element":"clipPath","parent":null,"attributes":{"id":"cut"}},
            {"element":"path","parent":2,"attributes":{"clip-path":"url(#half)"},"commands":[\(square(0, 10))]}
            """

        let picture = try paint("\(clips),\(shape(square(0, 10), "\"clip-path\":\"url(#cut)\""))")

        XCTAssertTrue(try pixel(picture, 25, 25).isNear(.white))
        XCTAssertTrue(try pixel(picture, 75, 75).isNear(.black))
        XCTAssertTrue(try pixel(picture, 75, 25).isNear(.black))
    }

    @MainActor
    func testClipPathsCutTheShape() throws {
        let clip = """
            {"element":"clipPath","parent":null,"attributes":{"id":"cut"}},
            {"element":"path","parent":0,"attributes":{},"commands":[\(square(0, 5))]}
            """

        let picture = try paint("\(clip),\(shape(square(0, 10), "\"clip-path\":\"url(#cut)\""))")

        XCTAssertTrue(try pixel(picture, 25, 25).isNear(.white))
        XCTAssertTrue(try pixel(picture, 75, 75).isNear(.black))
    }
}

@MainActor
final class LuxThemePlaybackTests: XCTestCase {
    private func wait(for condition: () -> Bool) async throws {
        let deadline = ContinuousClock.now + .seconds(30)
        while !condition() {
            if ContinuousClock.now > deadline {
                XCTFail("The player did not reach the expected state")
                return
            }
            try await Task.sleep(for: .milliseconds(20))
        }
    }

    private func serve(_ name: String) async throws -> (ClipServer, String) {
        let fixture = try XCTUnwrap(Bundle.module.url(forResource: name, withExtension: "mp4"))
        let server = try ClipServer(clip: Data(contentsOf: fixture))
        return (server, try await server.start())
    }

    func testADynamicRatioLatchesForEachItem() async throws {
        let (wide, wideAddress) = try await serve("h264_high_bframes")
        let (square, squareAddress) = try await serve("square")
        defer {
            wide.stop()
            square.stop()
        }
        let (player, model) = try themedModel(layout: .mobile, settings: ["ui.size.mode": "dynamic"])
        defer { try? player.close() }
        let view = LuxVideoUIView(player: player)
        view.frame = CGRect(x: 0, y: 0, width: 320, height: 180)

        try await player.load(wideAddress)
        try await wait { model.viewModel.size.latched }
        XCTAssertEqual(model.viewModel.size.ratio, CGFloat(5) / 3)

        try await player.load(squareAddress)
        try await wait { model.viewModel.size.latched && model.viewModel.size.ratio == 1 }
        XCTAssertEqual(model.viewModel.size.ratio, 1)
    }

    func testEachFitModeSetsThePictureGravityAndTheFill() async throws {
        let (server, address) = try await serve("h264_high_bframes")
        defer { server.stop() }
        let player = try LuxPlayer()
        defer { try? player.close() }
        let view = LuxVideoUIView(player: player)
        view.frame = CGRect(x: 0, y: 0, width: 200, height: 200)
        try await player.load(address)
        let picture = try XCTUnwrap(view.layer.sublayers?.first as? AVSampleBufferDisplayLayer)
        let fill = LuxUIThemeColor(space: "srgb", red: 0, green: 1, blue: 0)

        for (fit, gravity) in [
            (LuxVideoPresentation.Fit.contain, AVLayerVideoGravity.resizeAspect),
            (.cover, .resizeAspectFill),
            (.stretch, .resize),
        ] {
            view.presentation = LuxVideoPresentation(fit: fit, fill: fill)
            XCTAssertEqual(picture.videoGravity, gravity)
            XCTAssertEqual(view.backgroundColor?.cgColor.components?.map { Double($0) }, [0, 1, 0, 1])
        }
    }
}
