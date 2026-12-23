import Foundation
import LuxConsumer
import LuxPlayerUI
import Observation
import XCTest

private final class ChangeFlag: @unchecked Sendable {
    private let lock = NSLock()
    private var changed = false

    var isSet: Bool {
        lock.lock()
        defer { lock.unlock() }
        return changed
    }

    func set() {
        lock.lock()
        changed = true
        lock.unlock()
    }
}

@MainActor
final class LuxPlayerStateTests: XCTestCase {
    private func wait(
        for condition: () -> Bool, file: StaticString = #filePath, line: UInt = #line
    ) async throws {
        let deadline = ContinuousClock.now + .seconds(30)
        while !condition() {
            if ContinuousClock.now > deadline {
                XCTFail("The state did not reach the expected value", file: file, line: line)
                return
            }
            try await Task.sleep(for: .milliseconds(20))
        }
    }

    private func assertEmpty(_ state: LuxPlayerState, file: StaticString = #filePath, line: UInt = #line) {
        XCTAssertEqual(state.source, "", file: file, line: line)
        XCTAssertEqual(state.readyState, 0, file: file, line: line)
        XCTAssertEqual(state.currentTime, 0, file: file, line: line)
        XCTAssertTrue(state.duration.isNaN, file: file, line: line)
        XCTAssertTrue(state.isPaused, file: file, line: line)
        XCTAssertNil(state.mediaError, file: file, line: line)
        XCTAssertTrue(state.currentAdBreakTime.isNaN, file: file, line: line)
        XCTAssertEqual(state.audioTracks, [], file: file, line: line)
        XCTAssertEqual(state.videoTracks, [], file: file, line: line)
        XCTAssertEqual(state.buffered, [], file: file, line: line)
    }

    private func changes(_ read: () -> Void) -> ChangeFlag {
        let flag = ChangeFlag()
        withObservationTracking(read) { flag.set() }
        return flag
    }

    func testANewPlayerHasTheStateOfAnEmptyElement() throws {
        let player = try LuxPlayer()
        defer { try? player.close() }

        let state = player.state

        assertEmpty(state)
        XCTAssertTrue(player.state === state)
        XCTAssertEqual(state.volume, try player.volume)
        XCTAssertEqual(state.isMuted, try player.isMuted)
        XCTAssertEqual(state.playbackRate, try player.playbackRate)
        XCTAssertEqual(state.preload, try player.preload)
        XCTAssertEqual(state.preservesPitch, try player.preservesPitch)
    }

    func testStateTakesValuesSetBeforeItsFirstUse() throws {
        let player = try LuxPlayer()
        defer { try? player.close() }
        try player.setVolume(0.25)
        try player.setLoop(true)

        XCTAssertEqual(player.state.volume, 0.25)
        XCTAssertTrue(player.state.loop)
    }

    func testStateFollowsACallBeforeItReturns() throws {
        let player = try LuxPlayer()
        defer { try? player.close() }
        let state = player.state

        try player.setVolume(0.5)
        XCTAssertEqual(state.volume, 0.5)
        try player.setMuted(true)
        XCTAssertTrue(state.isMuted)
        try player.setPlaybackRate(1.5)
        XCTAssertEqual(state.playbackRate, 1.5)
        try player.setDefaultPlaybackRate(2)
        XCTAssertEqual(state.defaultPlaybackRate, 2)
        try player.setPreservesPitch(false)
        XCTAssertFalse(state.preservesPitch)
        try player.setAutoplay(true)
        XCTAssertTrue(state.autoplay)
        try player.setLoop(true)
        XCTAssertTrue(state.loop)
        try player.setPreload(.none)
        XCTAssertEqual(state.preload, .none)
    }

    func testOnlyReadersOfAChangedPropertyAreNotified() async throws {
        let player = try LuxPlayer()
        defer { try? player.close() }
        let state = player.state
        let muted = changes { _ = state.isMuted }
        let volume = changes { _ = state.volume }
        let duration = changes { _ = state.duration }

        try player.setVolume(0.5)
        try await Task.sleep(for: .milliseconds(100))

        XCTAssertTrue(volume.isSet)
        XCTAssertFalse(muted.isSet)
        XCTAssertFalse(duration.isSet)
    }

    func testStateFollowsAChangeMadeThroughTheControls() async throws {
        let player = try LuxPlayer()
        defer { try? player.close() }
        let state = player.state
        let ui = try LuxUI(player: player)

        try ui.dispatch(.setVolume(0.75))

        try await wait { state.volume == 0.75 }
    }

    func testStateFollowsPlaybackWithoutAnEventReader() async throws {
        let fixture = try XCTUnwrap(Bundle.module.url(forResource: "h264_high_bframes", withExtension: "mp4"))
        let server = try ClipServer(clip: Data(contentsOf: fixture))
        let address = try await server.start()
        defer { server.stop() }
        let player = try LuxPlayer()
        defer { try? player.close() }
        let state = player.state

        try await player.load(address)

        XCTAssertGreaterThan(state.readyState, 0)
        XCTAssertGreaterThan(state.duration, 0)
        XCTAssertEqual(state.source, address)
        XCTAssertTrue(state.isPaused)
        XCTAssertEqual(state.audioTracks, try player.audioTracks)
        XCTAssertEqual(state.videoTracks, try player.videoTracks)

        try await player.play()

        XCTAssertFalse(state.isPaused)
        try await wait { state.hasEnded && state.isPaused }
        XCTAssertGreaterThanOrEqual(state.currentTime, state.duration - 0.05)
        XCTAssertFalse(state.buffered.isEmpty)

        try player.close()

        assertEmpty(state)
    }

    func testTheStateOfAClosedPlayerIsEmpty() throws {
        let player = try LuxPlayer()
        try player.setSource("https://example.invalid/clip.mp4")
        try player.close()

        assertEmpty(player.state)
    }
}
