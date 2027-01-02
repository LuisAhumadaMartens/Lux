import AVFoundation
import Foundation
import LuxConsumer
import XCTest

@MainActor
final class LuxAudioSessionTests: XCTestCase {
    func testSystemNotificationsPauseAndResumePlayback() async throws {
        let clip = try XCTUnwrap(Bundle.module.url(forResource: "audio-aac", withExtension: "mp4"))
        let server = try ClipServer(clip: Data(contentsOf: clip))
        let address = try await server.start()
        defer { server.stop() }
        let player = try LuxPlayer()
        defer { try? player.close() }

        try player.setSetting(false, for: LuxSettings.audioSessionManage)
        try player.setSetting(true, for: LuxSettings.audioResumeAfterInterruption)
        try player.setSetting(true, for: LuxSettings.audioPauseOnRouteLoss)
        try await player.load(address)
        XCTAssertFalse(try player.audioTracks.isEmpty)
        try player.setPlaybackRate(0.5)
        try await player.play()
        XCTAssertFalse(try player.isPaused)

        await expectEvent(on: player, named: "pause on interruption", matching: isPause) {
            NotificationCenter.default.post(
                name: AVAudioSession.interruptionNotification,
                object: nil,
                userInfo: [AVAudioSessionInterruptionTypeKey: AVAudioSession.InterruptionType.began.rawValue])
        }
        XCTAssertTrue(try player.isPaused)
        XCTAssertFalse(player.state.hasEnded)

        await expectEvent(on: player, named: "playing after interruption", matching: isPlaying) {
            NotificationCenter.default.post(
                name: AVAudioSession.interruptionNotification,
                object: nil,
                userInfo: [
                    AVAudioSessionInterruptionTypeKey: AVAudioSession.InterruptionType.ended.rawValue,
                    AVAudioSessionInterruptionOptionKey: AVAudioSession.InterruptionOptions.shouldResume.rawValue,
                ])
        }
        XCTAssertFalse(try player.isPaused)

        await expectEvent(on: player, named: "pause on route loss", matching: isPause) {
            NotificationCenter.default.post(
                name: AVAudioSession.routeChangeNotification,
                object: nil,
                userInfo: [AVAudioSessionRouteChangeReasonKey: AVAudioSession.RouteChangeReason.oldDeviceUnavailable.rawValue])
        }
        XCTAssertTrue(try player.isPaused)
        XCTAssertFalse(player.state.hasEnded)
    }

    private func expectEvent(
        on player: LuxPlayer, named description: String, matching matches: @escaping (LuxEvent) -> Bool,
        after trigger: () -> Void
    ) async {
        let received = expectation(description: description)
        let events = player.events
        let observer = Task {
            for await event in events where matches(event) {
                received.fulfill()
                break
            }
        }
        defer { observer.cancel() }
        trigger()
        let result = await XCTWaiter.fulfillment(of: [received], timeout: 10)
        XCTAssertEqual(result, .completed, description)
    }

    private func isPause(_ event: LuxEvent) -> Bool {
        if case .pause = event { return true }
        return false
    }

    private func isPlaying(_ event: LuxEvent) -> Bool {
        if case .playing = event { return true }
        return false
    }
}
