import XCTest

private struct Report: Decodable {
    let sessionID: UUID
    let stream: String
    let state: String
    let readyState: UInt32
    let position: Double
    let seeking: Bool
    let scrubPreview: Bool
    let scrubPreviewCount: Int?
    let lastScrubPreviewPosition: Double?
    let duration: Double
    let volume: Double
    let muted: Bool
    let audio: String
    let captions: String
    let video: Bool
    let usesSampleBuffers: Bool
    let error: String
}

@MainActor
final class SmokeTests: XCTestCase {
    override func setUp() async throws {
        continueAfterFailure = false
    }

    private func startServer() async throws -> String {
        let resources = try XCTUnwrap(Bundle(for: SmokeTests.self).resourceURL)
        let server = try LoopbackServer(root: resources.appendingPathComponent("Fixtures"))
        addTeardownBlock { server.stop() }
        return try await server.start() + "/master.m3u8"
    }

    private func launch(_ arguments: [String], catalogueFixture: String? = nil) -> XCUIApplication {
        let app = XCUIApplication()
        app.launchArguments = ["-lux-report"] + arguments
        if let catalogueFixture {
            app.launchEnvironment["LUX_SAMPLE_CATALOGUE_FIXTURE_URL"] = catalogueFixture
        }
        app.launch()
        return app
    }

    private func report(in app: XCUIApplication) -> Report? {
        let label = app.staticTexts["sample.report"]
        guard label.exists else { return nil }
        return try? JSONDecoder().decode(Report.self, from: Data(label.label.utf8))
    }

    private func waitForPlayback(
        _ app: XCUIApplication, _ description: String, timeout: TimeInterval = 30,
        file: StaticString = #filePath, line: UInt = #line, until condition: (Report) -> Bool
    ) {
        let deadline = Date(timeIntervalSinceNow: timeout)
        var last: Report?
        repeat {
            if let report = report(in: app) {
                last = report
                if condition(report) {
                    return
                }
            }
            _ = XCTWaiter.wait(for: [XCTestExpectation(description: description)], timeout: 0.2)
        } while Date() < deadline
        XCTFail("Timed out waiting for \(description): \(String(describing: last))", file: file, line: line)
    }

    private func element(_ app: XCUIApplication, _ identifier: String) -> XCUIElement {
        app.descendants(matching: .any)[identifier].firstMatch
    }

    #if os(iOS)
    private func waitForBackground(_ app: XCUIApplication, file: StaticString = #filePath, line: UInt = #line) {
        let backgrounded = XCTNSPredicateExpectation(
            predicate: NSPredicate { _, _ in
                app.state == .runningBackground || app.state == .runningBackgroundSuspended
            },
            object: nil
        )
        XCTAssertEqual(
            XCTWaiter.wait(for: [backgrounded], timeout: 10), .completed,
            "Lux stayed in state \(app.state.rawValue) after pressing Home", file: file, line: line)
    }

    private func tap(_ app: XCUIApplication, _ identifier: String, file: StaticString = #filePath, line: UInt = #line) {
        let target = element(app, identifier)
        XCTAssertTrue(target.waitForExistence(timeout: 10), identifier, file: file, line: line)
        target.tap()
    }

    private func choose(_ app: XCUIApplication, submenu: String, itemPrefix: String, label: String) {
        if !element(app, "lux.menu").exists {
            tap(app, "lux.control.settings")
        }
        tap(app, "lux.menu.item.\(submenu)")
        let item = app.buttons.matching(
            NSPredicate(format: "identifier BEGINSWITH %@ AND label CONTAINS %@", "lux.menu.item.\(itemPrefix)", label)
        ).firstMatch
        XCTAssertTrue(item.waitForExistence(timeout: 10), label)
        item.tap()
    }

    private func closeMenu(_ app: XCUIApplication) {
        for _ in 0..<3 where element(app, "lux.menu").exists {
            tap(app, "lux.control.settings")
        }
        XCTAssertFalse(element(app, "lux.menu").exists)
    }

    private func enterPictureInPicture(_ app: XCUIApplication) throws {
        let button = element(app, "lux.control.pip")
        guard button.waitForExistence(timeout: 5) else {
            XCTAssertNotEqual(UIDevice.current.userInterfaceIdiom, .pad, "iPad offers Picture in Picture")
            return
        }
        element(app, "lux.control.seek_bar").coordinate(withNormalizedOffset: CGVector(dx: 0.05, dy: 0.5)).tap()
        waitForPlayback(app, "rewind") { $0.position < 10 }
        if report(in: app)?.state != "playing" {
            tap(app, "lux.control.play_pause")
        }
        waitForPlayback(app, "playback before Picture in Picture") { $0.state == "playing" && $0.position < 15 }
        let before = try XCTUnwrap(report(in: app)?.position)
        let controls = element(app, "lux.control.play_pause")
        XCTAssertTrue(controls.exists)
        button.tap()
        XCTAssertTrue(controls.waitForNonExistence(timeout: 15), "Lux's controls are suspended")
        waitForPlayback(app, "playback in Picture in Picture") { $0.state == "playing" && $0.position > before + 1 }
    }

    func testCatalogueToPlaybackAndBack() async throws {
        let stream = try await startServer()
        let app = launch(["-lux-setting", "ui.theme.options=controls=always"], catalogueFixture: stream)

        let fixture = element(app, "sample.entry.ui-smoke-fixture")
        XCTAssertTrue(fixture.waitForExistence(timeout: 10))
        fixture.tap()
        waitForPlayback(app, "catalogue fixture metadata") {
            $0.stream == "ui-smoke-fixture" && $0.state == "paused" && $0.duration > 29
        }

        tap(app, "lux.control.play_pause")
        waitForPlayback(app, "playback") { $0.state == "playing" && $0.position > 1 }

        tap(app, "lux.control.play_pause")
        waitForPlayback(app, "pause") { $0.state == "paused" }

        element(app, "lux.control.seek_bar").coordinate(withNormalizedOffset: CGVector(dx: 0.6, dy: 0.5)).tap()
        waitForPlayback(app, "seek") { $0.state == "paused" && $0.position > 15 }
        let seeked = try XCTUnwrap(report(in: app)?.position)

        waitForPlayback(app, "default audio") { $0.audio == "en" }
        choose(app, submenu: "audio", itemPrefix: "audio:", label: "Espanol")
        waitForPlayback(app, "audio change") { $0.audio == "es" }
        closeMenu(app)

        choose(app, submenu: "captions", itemPrefix: "captions:track:", label: "English")
        closeMenu(app)

        tap(app, "lux.control.play_pause")
        waitForPlayback(app, "captions") { $0.captions == "en" && $0.position > seeked + 1 }

        XCTAssertTrue(element(app, "sample.airplay").exists)

        tap(app, "sample.statistics")
        XCTAssertTrue(element(app, "sample.statistics.overlay").waitForExistence(timeout: 10))
        XCTAssertEqual(report(in: app)?.error, "")
        tap(app, "sample.statistics")
        XCTAssertTrue(element(app, "sample.statistics.overlay").waitForNonExistence(timeout: 10))

        try enterPictureInPicture(app)
        XCTAssertEqual(report(in: app)?.error, "")

        app.navigationBars.buttons.element(boundBy: 0).tap()
        XCTAssertTrue(fixture.waitForExistence(timeout: 10))

        tap(app, "sample.log")
        XCTAssertTrue(element(app, "sample.log.export").waitForExistence(timeout: 10))
    }

    func testOpensATypedAddress() async throws {
        let stream = try await startServer()
        let app = launch([])
        let address = app.textFields["sample.address"]
        XCTAssertTrue(address.waitForExistence(timeout: 10))
        address.tap()
        address.typeText(stream)
        tap(app, "sample.open")
        waitForPlayback(app, "typed address metadata") {
            $0.stream == stream && $0.state == "paused" && $0.duration > 29
        }
    }

    func testSampleBufferPlaybackContinuesAfterReturningFromHome() async throws {
        try XCTSkipUnless(UIDevice.current.userInterfaceIdiom == .phone,
                          "This test requires Home to move Lux fully into the background")
        let stream = try await startServer()
        let app = launch(["-lux-url", stream, "-lux-autoplay", "-lux-setting", "playback.path=pipeline"])
        waitForPlayback(app, "sample-buffer playback before going Home") {
            $0.state == "playing" && $0.video && $0.usesSampleBuffers && $0.position > 1
        }
        let before = try XCTUnwrap(report(in: app))

        XCUIDevice.shared.press(.home)
        waitForBackground(app)
        app.activate()
        XCTAssertTrue(app.wait(for: .runningForeground, timeout: 10))
        XCTAssertTrue(app.staticTexts["sample.report"].waitForExistence(timeout: 10))

        let foreground = try XCTUnwrap(report(in: app))
        XCTAssertEqual(foreground.sessionID, before.sessionID)
        let resumePosition = max(before.position, foreground.position)
        waitForPlayback(app, "the same sample-buffer session to advance after returning from Home") {
            $0.sessionID == before.sessionID && $0.state == "playing" && $0.video &&
                $0.usesSampleBuffers && $0.error.isEmpty && $0.position >= resumePosition + 1
        }
    }

    func testFullscreenAndRotationKeepPlaybackCaptionsAndTracks() async throws {
        let device = XCUIDevice.shared
        device.orientation = .portrait
        addTeardownBlock { @MainActor in device.orientation = .portrait }
        let stream = try await startServer()
        let app = launch(["-lux-url", stream, "-lux-loop", "-lux-setting", "ui.theme.options=controls=always"])
        waitForPlayback(app, "metadata") { $0.state == "paused" && $0.duration > 29 }
        choose(app, submenu: "audio", itemPrefix: "audio:", label: "Espanol")
        closeMenu(app)
        choose(app, submenu: "captions", itemPrefix: "captions:track:", label: "English")
        closeMenu(app)
        tap(app, "lux.control.play_pause")
        waitForPlayback(app, "playback") { $0.state == "playing" && $0.captions == "en" && $0.audio == "es" }

        let window = try XCTUnwrap(app.windows.allElementsBoundByIndex.first { !$0.frame.isEmpty })
        let phone = UIDevice.current.userInterfaceIdiom == .phone
        let fullscreen = element(app, "lux.fullscreen")
        XCTAssertFalse(fullscreen.exists)
        XCTAssertLessThan(window.frame.width, window.frame.height)

        tap(app, "lux.control.fullscreen")
        XCTAssertTrue(fullscreen.waitForExistence(timeout: 10))
        if phone {
            waitForWindow(window, "landscape") { $0.width > $0.height }
        }
        waitForAdvance(app, "playback in fullscreen")

        device.orientation = .landscapeRight
        waitForAdvance(app, "playback after rotating")

        tap(app, "lux.control.fullscreen")
        XCTAssertTrue(fullscreen.waitForNonExistence(timeout: 10))
        if phone {
            waitForWindow(window, "portrait") { $0.width < $0.height }
        }
        let left = try XCTUnwrap(report(in: app))
        XCTAssertEqual(left.captions, "en")
        XCTAssertEqual(left.audio, "es")
        XCTAssertEqual(left.error, "")
        waitForPlayback(app, "playback after leaving fullscreen") {
            $0.state == "playing" && abs($0.position - left.position) > 1
        }
    }

    private func waitForWindow(
        _ window: XCUIElement, _ description: String,
        file: StaticString = #filePath, line: UInt = #line, until condition: (CGRect) -> Bool
    ) {
        let deadline = Date(timeIntervalSinceNow: 10)
        repeat {
            if condition(window.frame) {
                return
            }
            _ = XCTWaiter.wait(for: [XCTestExpectation(description: description)], timeout: 0.2)
        } while Date() < deadline
        XCTFail("Timed out waiting for a \(description) window: \(window.frame)", file: file, line: line)
    }

    private func waitForAdvance(
        _ app: XCUIApplication, _ description: String, file: StaticString = #filePath, line: UInt = #line
    ) {
        let bar = element(app, "lux.fullscreen").descendants(matching: .any)["lux.control.seek_bar"].firstMatch
        let before = report(in: app)
        guard bar.waitForExistence(timeout: 10), let start = bar.value as? String else {
            XCTFail("\(description): seek bar unavailable, playback \(String(describing: before))", file: file, line: line)
            return
        }
        let moved = XCTNSPredicateExpectation(
            predicate: NSPredicate { _, _ in
                guard bar.exists, let current = bar.value as? String else { return false }
                return current != start
            },
            object: nil
        )
        if XCTWaiter.wait(for: [moved], timeout: 10) != .completed {
            let after = report(in: app)
            XCTFail(
                "\(description): seek bar stayed at \(start); playback before \(String(describing: before)), " +
                    "after \(String(describing: after))", file: file, line: line)
        }
    }

    func testATapBringsHiddenControlsBack() async throws {
        let stream = try await startServer()
        let app = launch(["-lux-url", stream, "-lux-loop"])
        waitForPlayback(app, "metadata") { $0.state == "paused" && $0.duration > 29 }
        tap(app, "lux.control.play_pause")
        waitForPlayback(app, "playback") { $0.state == "playing" }
        let controls = app.descendants(matching: .any)
            .matching(NSPredicate(format: "identifier BEGINSWITH %@", "lux.control.")).firstMatch
        guard controls.waitForNonExistence(timeout: 20) else {
            XCTFail("Controls stayed visible during playback: \(String(describing: report(in: app)))")
            return
        }

        app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.4)).tap()

        XCTAssertTrue(element(app, "lux.control.play_pause").waitForExistence(timeout: 10))
    }

    func testSettingsComeFromTheSchemaAndRefuseBadValues() {
        let app = launch([])
        tap(app, "sample.settings")
        let search = app.searchFields.firstMatch
        XCTAssertTrue(search.waitForExistence(timeout: 10))
        search.tap()
        search.typeText("ui.controls.auto_hide_ms")
        tap(app, "sample.setting.ui.controls.auto_hide_ms")
        let field = app.textFields["sample.setting.field"]
        XCTAssertTrue(field.waitForExistence(timeout: 10))
        field.tap()
        field.typeText("x\n")
        XCTAssertTrue(element(app, "sample.setting.error").waitForExistence(timeout: 10))
    }
    #endif

    #if os(tvOS)
    func testRemoteAdjustsVolumeMutesAndEntersFullscreen() async throws {
        let stream = try await startServer()
        let app = launch(["-lux-url", stream, "-lux-setting", "ui.controls.auto_hide_ms=60000",
                          "-lux-setting", "ui.controls.volume_step=0.1"])
        waitForPlayback(app, "metadata") { $0.state == "paused" && $0.duration > 29 }

        let remote = XCUIRemote.shared
        let volume = element(app, "lux.control.volume")
        let mute = element(app, "lux.control.mute")
        let fullscreenButton = element(app, "lux.control.fullscreen")
        let fullscreen = element(app, "lux.fullscreen")
        func assertVolume(_ expected: Double, muted: Bool = false, line: UInt = #line) {
            waitForPlayback(app, "volume \(expected) and muted \(muted)", timeout: 5, line: line) {
                abs($0.volume - expected) < 0.001 && $0.muted == muted
            }
        }

        focusSettings(app, remote: remote)
        remote.press(.right)
        XCTAssertTrue(mute.wait(for: \.hasFocus, toEqual: true, timeout: 5))
        remote.press(.right)
        XCTAssertTrue(volume.wait(for: \.hasFocus, toEqual: true, timeout: 5))
        assertVolume(1)

        remote.press(.select)
        XCTAssertTrue(volume.wait(for: \.isSelected, toEqual: true, timeout: 5))
        remote.press(.left)
        assertVolume(0.9)
        XCTAssertTrue(volume.hasFocus)
        remote.press(.right)
        assertVolume(1)
        XCTAssertTrue(volume.hasFocus)
        remote.press(.left)
        assertVolume(0.9)
        remote.press(.select)
        XCTAssertTrue(volume.wait(for: \.isSelected, toEqual: false, timeout: 5))

        remote.press(.left)
        XCTAssertTrue(mute.wait(for: \.hasFocus, toEqual: true, timeout: 5))
        remote.press(.select)
        assertVolume(0.9, muted: true)
        remote.press(.select)
        assertVolume(0.9)

        remote.press(.right)
        XCTAssertTrue(volume.wait(for: \.hasFocus, toEqual: true, timeout: 5))
        remote.press(.select)
        XCTAssertTrue(volume.wait(for: \.isSelected, toEqual: true, timeout: 5))
        remote.press(.menu)
        XCTAssertTrue(volume.wait(for: \.isSelected, toEqual: false, timeout: 5))
        remote.press(.right)
        XCTAssertTrue(fullscreenButton.wait(for: \.hasFocus, toEqual: true, timeout: 5))
        XCTAssertFalse(fullscreen.exists)
        remote.press(.select)
        XCTAssertTrue(fullscreen.waitForExistence(timeout: 10))
        remote.press(.menu)
        XCTAssertTrue(fullscreen.waitForNonExistence(timeout: 10))
    }

    func testRemoteEntersFullscreenWithVolumeLeftToTheTelevision() async throws {
        let stream = try await startServer()
        let app = launch(["-lux-url", stream, "-lux-setting", "ui.theme.options=controls=always"])
        waitForPlayback(app, "metadata") { $0.state == "paused" && $0.duration > 29 }

        let remote = XCUIRemote.shared
        let fullscreenButton = element(app, "lux.control.fullscreen")
        let fullscreen = element(app, "lux.fullscreen")
        focusControl(fullscreenButton, in: app, remote: remote)
        XCTAssertFalse(element(app, "lux.control.volume").exists)
        XCTAssertFalse(element(app, "lux.control.mute").exists)
        XCTAssertFalse(fullscreen.exists)
        remote.press(.select)
        XCTAssertTrue(fullscreen.waitForExistence(timeout: 10))
        focusControl(fullscreenButton, in: app, remote: remote)
        remote.press(.select)
        XCTAssertTrue(fullscreen.waitForNonExistence(timeout: 10))
    }

    func testRemoteChangesAudioAndCaptionsOnLoadedMedia() async throws {
        let stream = try await startServer()
        let app = launch(["-lux-url", stream, "-lux-setting", "ui.theme.options=controls=always"])
        waitForPlayback(app, "default tracks") {
            $0.state == "paused" && $0.duration > 29 && $0.audio == "en" && $0.captions.isEmpty
        }

        let remote = XCUIRemote.shared
        chooseWithRemote(app, remote: remote, submenu: "audio", itemPrefix: "audio:", label: "Espanol")
        waitForPlayback(app, "Spanish audio") { $0.audio == "es" }

        chooseWithRemote(app, remote: remote, submenu: "captions", itemPrefix: "captions:track:", label: "English")
        waitForPlayback(app, "English captions") { $0.audio == "es" && $0.captions == "en" }

        remote.press(.playPause)
        waitForPlayback(app, "playback with selected tracks") {
            $0.state == "playing" && $0.position > 1 && $0.audio == "es" && $0.captions == "en"
        }
    }

    func testRemoteSeeksForwardAndBackwardOnLoadedMedia() async throws {
        let stream = try await startServer()
        let app = launch(["-lux-url", stream, "-lux-setting", "ui.theme.options=controls=always",
                          "-lux-setting", "ui.tv.seek_step_ms=2000"])
        waitForPlayback(app, "metadata") { $0.state == "paused" && $0.duration > 29 }
        let start = try XCTUnwrap(report(in: app)?.position)

        let remote = XCUIRemote.shared
        let seek = app.descendants(matching: .any)["lux.control.seek_bar"].firstMatch
        XCTAssertTrue(seek.waitForExistence(timeout: 10))
        XCTAssertTrue(seek.isEnabled)
        if !seek.hasFocus {
            focusSettings(app, remote: remote)
            remote.press(.up)
        }
        XCTAssertTrue(seek.wait(for: \.hasFocus, toEqual: true, timeout: 5))

        for (button, offset): (XCUIRemote.Button, Double) in [(.right, 2), (.right, 4), (.left, 2)] {
            remote.press(button)
            waitForPlayback(app, "seek to \(start + offset) seconds") {
                $0.state == "paused" && !$0.seeking && !$0.scrubPreview && abs($0.position - start - offset) < 0.25
            }
            XCTAssertTrue(seek.hasFocus)
        }

        for (button, direction): (XCUIRemote.Button, Double) in [(.right, 1), (.left, -1)] {
            let beforeHold = try XCTUnwrap(report(in: app))
            let previewCount = try XCTUnwrap(beforeHold.scrubPreviewCount)
            remote.press(button, forDuration: 2)
            waitForPlayback(app, "held \(button) to seek by at least three steps") {
                $0.state == "paused" && !$0.seeking && !$0.scrubPreview
                    && direction * ($0.position - beforeHold.position) >= 5.75
            }
            let afterHold = try XCTUnwrap(report(in: app))
            let preview = try XCTUnwrap(afterHold.lastScrubPreviewPosition)
            XCTAssertEqual(afterHold.scrubPreviewCount, previewCount + 1)
            XCTAssertGreaterThanOrEqual(direction * (preview - beforeHold.position), 5.75)
            XCTAssertEqual(afterHold.position, preview, accuracy: 0.25)
            XCTAssertTrue(seek.hasFocus)
        }
    }

    private func chooseWithRemote(
        _ app: XCUIApplication, remote: XCUIRemote, submenu: String, itemPrefix: String, label: String
    ) {
        focusSettings(app, remote: remote)
        remote.press(.select)

        let menu = app.descendants(matching: .any)["lux.menu"]
        XCTAssertTrue(menu.waitForExistence(timeout: 5))
        selectMenuButton(menu.buttons["lux.menu.item.\(submenu)"], in: menu, remote: remote)
        let item = menu.buttons.matching(
            NSPredicate(format: "identifier BEGINSWITH %@ AND label CONTAINS %@", "lux.menu.item.\(itemPrefix)", label)
        ).firstMatch
        selectMenuButton(item, in: menu, remote: remote)
        XCTAssertTrue(menu.exists)
        remote.press(.menu)
        XCTAssertTrue(menu.waitForNonExistence(timeout: 5))
    }

    private func focusSettings(_ app: XCUIApplication, remote: XCUIRemote) {
        focusControl(app.buttons["lux.control.settings"], in: app, remote: remote)
    }

    private func focusControl(_ target: XCUIElement, in app: XCUIApplication, remote: XCUIRemote) {
        XCTAssertTrue(target.waitForExistence(timeout: 10))
        let controls = app.descendants(matching: .any).matching(
            NSPredicate(format: "identifier BEGINSWITH %@", "lux.control.")
        )
        for _ in 0..<controls.count where !target.hasFocus {
            if let focused = controls.allElementsBoundByIndex.first(where: \.hasFocus) {
                XCTAssertTrue(focused.isEnabled, focused.identifier)
                XCTAssertFalse(focused.frame.isEmpty, focused.identifier)
                if focused.identifier == "lux.control.seek_bar" {
                    remote.press(.down)
                } else {
                    remote.press(focused.frame.midX < target.frame.midX ? .right : .left)
                }
            } else {
                remote.press(.down)
            }
        }
        XCTAssertTrue(target.hasFocus)
    }

    private func selectMenuButton(_ button: XCUIElement, in menu: XCUIElement, remote: XCUIRemote) {
        XCTAssertTrue(button.waitForExistence(timeout: 5))
        for _ in 0...menu.buttons.count where !button.hasFocus {
            let focused = menu.buttons.allElementsBoundByIndex.first(where: \.hasFocus)
            remote.press(focused.map { $0.frame.midY < button.frame.midY ? .down : .up } ?? .up)
        }
        XCTAssertTrue(button.hasFocus, button.identifier)
        XCTAssertTrue(button.isEnabled)
        remote.press(.select)
    }

    func testAStreamPlaysAndTheRemoteReturnsToTheCatalogue() async throws {
        let stream = try await startServer()
        let app = launch(["-lux-url", stream, "-lux-autoplay"])
        waitForPlayback(app, "playback") { $0.state == "playing" && $0.position > 1 }

        let player = app.staticTexts["sample.report"]
        for _ in 0..<3 where player.exists {
            XCUIRemote.shared.press(.menu)
            _ = player.waitForNonExistence(timeout: 3)
        }

        XCTAssertFalse(player.exists)
        XCTAssertTrue(app.descendants(matching: .any)["sample.address"].firstMatch.waitForExistence(timeout: 10))
    }
    #endif
}
