import Lux
import LuxConsumer
import LuxPlayerUI
import XCTest

final class LuxUIBindingTests: XCTestCase {
    @MainActor
    private func makeUI(layout: LuxUILayout = .mobile) throws -> (LuxPlayer, LuxUI) {
        let player = try LuxPlayer()
        let ui = try LuxUI(player: player, layout: layout)
        return (player, ui)
    }

    @MainActor
    private func decodeControls(_ ui: LuxUI) throws -> LuxUIControls {
        _ = try ui.takeFrame()
        return try JSONDecoder().decode(LuxUIControls.self, from: ui.sectionJSON(.controls))
    }

    @MainActor
    func testFirstFrameReportsEverySection() throws {
        let (player, ui) = try makeUI()
        let frame = try ui.takeFrame()
        XCTAssertEqual(
            frame.changedSections,
            [.controls, .menu, .seekBar, .focus, .announcements, .modes, .layout, .progress, .size])
        XCTAssertEqual(frame.versions.count, LuxUISection.allCases.count)
        XCTAssertFalse(try ui.sectionJSON(.size).isEmpty)
        let second = try ui.takeFrame()
        XCTAssertTrue(second.changedSections.isEmpty)
        for section in [
            LuxUISection.themePalette, .themeTokens, .themeIcons,
            .themeAnimations, .themeSurfaces,
        ] {
            XCTAssertThrowsError(try ui.sectionJSON(section))
        }
        XCTAssertNoThrow(try ui.sectionJSON(.layout))
        XCTAssertNoThrow(try ui.sectionJSON(.progress))
        XCTAssertNoThrow(try ui.reportContexts(LuxUIContexts(scheme: .light, density: .phone)))
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testControlsSectionDescribesTheBuiltInControls() throws {
        let (player, ui) = try makeUI()
        _ = try ui.takeFrame()
        let controls = try decodeControls(ui)
        let names = Set(controls.items.map(\.name))
        for name in ["seek_bar", "play_pause", "mute", "volume", "settings", "fullscreen"] {
            XCTAssertTrue(names.contains(name), name)
        }
        let seek = try XCTUnwrap(controls.items.first { $0.name == "seek_bar" })
        XCTAssertEqual(seek.role, "slider")
        XCTAssertEqual(seek.slot, "progress")
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testASecondUIForTheSamePlayerIsRejected() throws {
        let (player, ui) = try makeUI()
        XCTAssertThrowsError(try LuxUI(player: player)) { error in
            XCTAssertEqual(error as? LuxError, .invalidArgument)
        }
        ui.close()
        XCTAssertNoThrow(try LuxUI(player: player))
    }

    @MainActor
    func testFullscreenRequestsAreHostEffectsConfirmedByThePlatform() throws {
        let (player, ui) = try makeUI()
        _ = try ui.takeFrame()
        try ui.dispatch(.toggleFullscreen)
        XCTAssertEqual(try ui.pollEffect(), .requestPresentation(.fullscreen))
        XCTAssertNil(try ui.pollEffect())
        try ui.notifyPresentation(.fullscreen)
        _ = try ui.takeFrame()
        let modes = try JSONDecoder().decode(LuxUIModes.self, from: ui.sectionJSON(.modes))
        XCTAssertEqual(modes.presentation, "fullscreen")
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testCustomControlsRoundTripThroughTheMachine() throws {
        let (player, ui) = try makeUI()
        _ = try ui.takeFrame()
        let identifier = try ui.registerControl(
            name: "share", labelKey: "menu.literal", iconToken: "icon.dot", slot: .trailing)
        XCTAssertGreaterThan(identifier, 0)
        XCTAssertThrowsError(
            try ui.registerControl(name: "share", labelKey: "menu.literal", iconToken: "icon.dot", slot: .trailing))
        let control = try XCTUnwrap(decodeControls(ui).items.first { $0.name == "share" })
        XCTAssertEqual(control.controlID, Int(identifier))
        XCTAssertEqual(control.kind, "custom")
        try ui.dispatch(.activateCustom(controlID: Int32(identifier)))
        XCTAssertEqual(try ui.pollEffect(), .customAction(name: "share"))
        try ui.updateControl(name: "share", visible: false)
        let hidden = try XCTUnwrap(decodeControls(ui).items.first { $0.name == "share" })
        XCTAssertFalse(hidden.visible)
        XCTAssertThrowsError(try ui.updateControl(name: "missing", visible: true))
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testFramesStreamReportsChangedSections() throws {
        let (player, ui) = try makeUI()
        _ = try ui.takeFrame()
        let frames = ui.frames
        try ui.dispatch(.openMenu)
        let expectation = expectation(description: "frame delivered")
        let task = Task { @MainActor in
            var iterator = frames.makeAsyncIterator()
            let frame = await iterator.next()
            XCTAssertTrue(frame?.changedSections.contains(.menu) == true)
            expectation.fulfill()
        }
        wait(for: [expectation], timeout: 5)
        task.cancel()
        _ = try ui.takeFrame()
        let menu = try JSONDecoder().decode(LuxUIMenu.self, from: ui.sectionJSON(.menu))
        XCTAssertTrue(menu.open)
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testKeysAreHandledByTheMachine() throws {
        let (player, ui) = try makeUI(layout: .desktop)
        _ = try ui.takeFrame()
        XCTAssertTrue(try ui.dispatchKey("m"))
        XCTAssertFalse(try ui.dispatchKey("NoSuchKey"))
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testClosedUIRejectsUse() throws {
        let (player, ui) = try makeUI()
        ui.close()
        XCTAssertThrowsError(try ui.dispatch(.play)) { error in
            XCTAssertEqual(error as? LuxError, .invalidHandle)
        }
        XCTAssertThrowsError(try ui.takeFrame())
        withExtendedLifetime(player) {}
    }

    @MainActor
    func testNowAdvancesWithTheMachineClock() throws {
        let (player, ui) = try makeUI()
        let first = try ui.nowMicroseconds
        let second = try ui.nowMicroseconds
        XCTAssertGreaterThanOrEqual(second, first)
        withExtendedLifetime(player) {}
    }
}
