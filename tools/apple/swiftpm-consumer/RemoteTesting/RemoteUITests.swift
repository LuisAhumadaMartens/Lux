import XCTest

@MainActor
final class RemoteUITests: XCTestCase {
    #if os(iOS)
    func testPlayerControlsPassAccessibilityAudit() throws {
        continueAfterFailure = false
        let app = XCUIApplication()
        app.launch()

        let mute = app.buttons["lux.control.mute"]
        XCTAssertTrue(mute.waitForExistence(timeout: 5))
        XCTAssertTrue(mute.isEnabled)
        XCTAssertTrue(app.descendants(matching: .any)["lux.control.seek_bar"].exists)
        try app.performAccessibilityAudit()
    }
    #endif

    #if os(tvOS)
    func testRemoteFocusSkipsUnavailableControls() {
        continueAfterFailure = false
        let app = XCUIApplication()
        app.launch()

        let remote = XCUIRemote.shared
        let controls = app.descendants(matching: .any)
            .matching(NSPredicate(format: "identifier BEGINSWITH %@", "lux.control."))
        let play = controls["lux.control.play_pause"]
        let live = controls["lux.control.live"]

        assertFocused("mute", in: controls)
        XCTAssertTrue(play.exists)
        XCTAssertFalse(play.isEnabled)
        XCTAssertFalse(live.exists)

        remote.press(.left)
        assertFocused("mute", in: controls)

        remote.press(.up)
        assertFocused("mute", in: controls)

        for name in ["volume", "settings", "fullscreen"] {
            remote.press(.right)
            assertFocused(name, in: controls)
        }

        remote.press(.right)
        assertFocused("fullscreen", in: controls)

        remote.press(.down)
        assertFocused("fullscreen", in: controls)

        for name in ["settings", "volume", "mute"] {
            remote.press(.left)
            assertFocused(name, in: controls)
        }

        for _ in 0..<2 {
            for (button, name): (XCUIRemote.Button, String) in [
                (.right, "volume"), (.right, "settings"), (.left, "volume"), (.left, "mute"),
            ] {
                remote.press(button)
                assertFocused(name, in: controls)
            }
        }
    }

    func testRemoteClosesSettingsThenControlsThenPlayer() throws {
        continueAfterFailure = false
        let app = XCUIApplication()
        app.launch()

        let remote = XCUIRemote.shared
        let controls = app.descendants(matching: .any)
            .matching(NSPredicate(format: "identifier BEGINSWITH %@", "lux.control."))
        let play = app.buttons["lux.control.play_pause"]
        let mute = app.buttons["lux.control.mute"]
        let settings = app.buttons["lux.control.settings"]
        let menu = app.descendants(matching: .any)["lux.menu"]
        let closed = app.staticTexts["host.closed"]
        XCTAssertTrue(mute.wait(for: \.hasFocus, toEqual: true, timeout: 5))
        XCTAssertTrue(play.exists)
        XCTAssertFalse(play.isEnabled)

        for _ in 0..<12 {
            if settings.hasFocus { break }
            let focus = try XCTUnwrap(controls.allElementsBoundByIndex.first(where: \.hasFocus))
            XCTAssertTrue(focus.isEnabled, focus.identifier)
            remote.press(.right)
        }
        XCTAssertTrue(settings.hasFocus)
        remote.press(.select)
        XCTAssertTrue(menu.waitForExistence(timeout: 5))

        remote.press(.menu)
        XCTAssertTrue(menu.waitForNonExistence(timeout: 5))
        XCTAssertTrue(play.exists)
        XCTAssertFalse(closed.exists)

        remote.press(.menu)
        XCTAssertTrue(play.waitForNonExistence(timeout: 5))
        XCTAssertFalse(closed.exists)

        remote.press(.menu)
        XCTAssertTrue(closed.waitForExistence(timeout: 5))
    }

    private func assertFocused(
        _ name: String, in controls: XCUIElementQuery, file: StaticString = #filePath, line: UInt = #line
    ) {
        let control = controls["lux.control.\(name)"]
        guard control.waitForExistence(timeout: 5) else {
            XCTFail("Missing control \(name)", file: file, line: line)
            return
        }
        XCTAssertTrue(control.wait(for: \.hasFocus, toEqual: true, timeout: 5), name, file: file, line: line)
        XCTAssertTrue(control.isEnabled, name, file: file, line: line)
        XCTAssertFalse(control.frame.isEmpty, name, file: file, line: line)
    }
    #endif
}
