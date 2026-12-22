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
    #endif
}
