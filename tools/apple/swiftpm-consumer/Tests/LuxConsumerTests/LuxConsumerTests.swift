import Darwin
import Lux
import LuxConsumer
import XCTest

final class LuxConsumerTests: XCTestCase {
    @MainActor
    func testLifecycleLoop() async throws {
        guard ProcessInfo.processInfo.environment["LUX_CHECK_LIFECYCLE_HEAP"] == "1" else {
            try await runLifecycleIterations(1000)
            return
        }
        let process = try XCTUnwrap(dlopen(nil, RTLD_LAZY))
        defer { dlclose(process) }
        let symbol = try XCTUnwrap(dlsym(process, "__sanitizer_get_current_allocated_bytes"))
        let allocatedBytes = unsafeBitCast(symbol, to: (@convention(c) () -> UInt).self)
        try await runLifecycleIterations(100)
        let before = allocatedBytes()
        try await runLifecycleIterations(1000)
        let after = allocatedBytes()
        let allowance: UInt = 64 * 1024
        let report = "Lux lifecycle heap: \(before) bytes before, \(after) after, \(allowance) allowed growth"
        print(report)
        let attachment = XCTAttachment(string: report)
        attachment.name = "Lifecycle heap"
        attachment.lifetime = .keepAlways
        add(attachment)
        XCTAssertLessThanOrEqual(after, before + allowance, report)
    }

    @MainActor
    private func runLifecycleIterations(_ count: Int) async throws {
        for _ in 0..<count {
            try autoreleasepool {
                let player = try LuxPlayer()
                try player.load()
            }
            await Task.yield()
        }
    }

    @MainActor
    func testCallbacksAreDeliveredOnMainActor() async throws {
        let player = try LuxPlayer()
        let events = player.events
        let received = expectation(description: "volume change delivered")
        let task = Task { @MainActor in
            var iterator = events.makeAsyncIterator()
            let event = await iterator.next()
            guard case .volumeChange = event else {
                XCTFail("Expected a volume change, got \(String(describing: event))")
                received.fulfill()
                return
            }
            XCTAssertTrue(Thread.isMainThread)
            received.fulfill()
        }
        defer { task.cancel() }
        try player.setVolume(0.5)
        let result = await XCTWaiter.fulfillment(of: [received], timeout: 5)
        withExtendedLifetime(player) {}
        XCTAssertEqual(result, .completed)
    }

    @MainActor
    func testCancellingEventSubscriberKeepsNewerSubscriberActive() async throws {
        let player = try LuxPlayer()
        let cancelledStream = player.events
        let cancelledTask = Task { @MainActor in
            var iterator = cancelledStream.makeAsyncIterator()
            _ = await iterator.next()
        }
        await Task.yield()

        let activeStream = player.events
        let eventExpectation = expectation(description: "active subscriber receives an event")
        let activeTask = Task { @MainActor in
            var activeIterator = activeStream.makeAsyncIterator()
            let event = await activeIterator.next()
            guard case .volumeChange = event else {
                XCTFail("Expected a volume change, got \(String(describing: event))")
                eventExpectation.fulfill()
                return
            }
            eventExpectation.fulfill()
        }
        defer { activeTask.cancel() }
        cancelledTask.cancel()
        await cancelledTask.value
        await Task.yield()

        try player.setVolume(0.5)
        let result = await XCTWaiter.fulfillment(of: [eventExpectation], timeout: 5)
        withExtendedLifetime(player) {}
        XCTAssertEqual(result, .completed)
    }

    @MainActor
    func testEventsAreDeliveredToEachSubscriber() async throws {
        let player = try LuxPlayer()
        let first = player.events
        let second = player.events
        let received = expectation(description: "both subscribers receive the event")
        received.expectedFulfillmentCount = 2
        let tasks = [first, second].map { stream in
            Task { @MainActor in
                var iterator = stream.makeAsyncIterator()
                let event = await iterator.next()
                guard case .volumeChange = event else {
                    XCTFail("Expected a volume change, got \(String(describing: event))")
                    received.fulfill()
                    return
                }
                received.fulfill()
            }
        }
        defer { tasks.forEach { $0.cancel() } }
        try player.setVolume(0.5)
        let result = await XCTWaiter.fulfillment(of: [received], timeout: 5)
        withExtendedLifetime(player) {}
        XCTAssertEqual(result, .completed)
    }

    @MainActor
    func testMediaStateControlsAndTimeline() throws {
        let player = try LuxPlayer()

        XCTAssertTrue(try player.isPaused)
        XCTAssertFalse(try player.hasEnded)
        XCTAssertFalse(try player.autoplay)
        XCTAssertFalse(try player.loop)

        try player.setAutoplay(true)
        try player.setLoop(true)
        try player.setPreload(.none)
        try player.setDefaultPlaybackRate(1.25)
        try player.setPreservesPitch(false)

        XCTAssertTrue(try player.autoplay)
        XCTAssertTrue(try player.loop)
        XCTAssertEqual(try player.preload, .none)
        XCTAssertEqual(try player.defaultPlaybackRate, 1.25)
        XCTAssertFalse(try player.preservesPitch)
        let duration = try player.duration
        XCTAssertTrue(duration.isNaN || duration >= 0)
        XCTAssertTrue(try player.buffered.isEmpty)
        XCTAssertTrue(try player.seekable.isEmpty)
        XCTAssertNil(try player.startDate)
        XCTAssertNil(try player.date(at: 0))
        XCTAssertNil(try player.date(at: .nan))
        XCTAssertFalse(try player.isAtLiveEdge)
        XCTAssertNil(try player.liveLatency)
        XCTAssertNil(try player.targetLatency)
        XCTAssertFalse(try player.seekToLive())
        XCTAssertEqual(try player.contentTime, 0)
        _ = try player.seekToContentTime(0)
        XCTAssertThrowsError(try player.seekToContentTime(.nan))
        XCTAssertTrue(try player.adBreaks.isEmpty)
        XCTAssertNil(try player.currentAdBreak)
        XCTAssertTrue(try player.currentAdBreakTime.isNaN)
        XCTAssertTrue(try player.setStitchedAdBreaks([
            LuxStitchedAdBreak(id: "pre", start: 0, duration: 5),
            LuxStitchedAdBreak(id: "mid", start: 20, duration: 10),
        ]))
        XCTAssertEqual(try player.adBreaks.last, LuxAdBreak(id: "mid", start: 20, end: 30, contentStart: 15, contentResume: 15))
        XCTAssertEqual(try player.currentAdBreak?.id, "pre")
        XCTAssertEqual(try player.currentAdBreakTime, 0)
        XCTAssertFalse(try player.setStitchedAdBreaks([
            LuxStitchedAdBreak(id: "a", start: 0, duration: 10),
            LuxStitchedAdBreak(id: "b", start: 5, duration: 10),
        ]))
        XCTAssertEqual(try player.adBreaks.count, 2)
        XCTAssertTrue(try player.setStitchedAdBreaks([]))
        XCTAssertNil(try player.currentAdBreak)
        XCTAssertEqual(try player.canPlayType("text/plain"), .none)

        XCTAssertThrowsError(try player.fastSeek(to: .nan)) {
            XCTAssertEqual($0 as? LuxError, .invalidArgument)
        }
        XCTAssertThrowsError(try player.setPreload(.unknown(3))) {
            XCTAssertEqual($0 as? LuxError, .invalidArgument)
        }
    }

    @MainActor
    func testAppSettingsSitBelowUserSettingsUntilTheUserSettingIsReset() throws {
        let player = try LuxPlayer()
        let key = "text.font_size_percent"

        try player.setAppSetting("150", for: key)
        XCTAssertEqual(try player.setting(for: key), "150")
        try player.setSetting("200", for: key)
        try player.setAppSetting("120", for: key)
        XCTAssertEqual(try player.setting(for: key), "200")
        try player.resetUserSetting(for: key)
        XCTAssertEqual(try player.setting(for: key), "120")

        XCTAssertThrowsError(try player.setAppSetting("10", for: key)) {
            XCTAssertEqual($0 as? LuxError, .invalidArgument)
        }
        XCTAssertThrowsError(try player.resetUserSetting(for: "missing.key")) {
            XCTAssertEqual($0 as? LuxError, .invalidArgument)
        }
    }

    @MainActor
    func testCloseDestroysPlayerAndIsIdempotent() throws {
        let player = try LuxPlayer()
        try player.close()
        try player.close()

        XCTAssertThrowsError(try player.currentTime) {
            XCTAssertEqual($0 as? LuxError, .invalidHandle)
        }
    }

    @MainActor
    func testStitchedAdBreakRulesAndSkipControl() throws {
        let player = try LuxPlayer()
        XCTAssertTrue(try player.setStitchedAdBreaks([
            LuxStitchedAdBreak(
                id: "pre", start: 0, duration: 15,
                skipControlOffset: 5, skipControlDuration: 8, restrictSkip: true),
            LuxStitchedAdBreak(id: "mid", start: 40, duration: 10, restrictJump: true),
        ]))
        XCTAssertEqual(try player.adBreaks, [
            LuxAdBreak(
                id: "pre", start: 0, end: 15, contentStart: 0, contentResume: 0,
                skipControlOffset: 5, skipControlDuration: 8, restrictSkip: true),
            LuxAdBreak(id: "mid", start: 40, end: 50, contentStart: 25, contentResume: 25, restrictJump: true),
        ])
        XCTAssertEqual(try player.currentAdBreak?.skipControlOffset, 5)
        XCTAssertFalse(try player.canSkipAdBreak)
        XCTAssertFalse(try player.skipAdBreak())
    }

    @MainActor
    func testServerGuidedAdBreaksPlaceTheBreaksOnTheContent() throws {
        let player = try LuxPlayer()
        XCTAssertTrue(try player.setServerGuidedAdBreaks([
            LuxServerGuidedAdBreak(id: "pre", contentStart: 0, duration: 10, resumeOffset: 0),
            LuxServerGuidedAdBreak(
                id: "mid", contentStart: 20, duration: 15,
                skipControlOffset: 5, restrictJump: true),
        ]))
        XCTAssertEqual(try player.adBreaks.last, LuxAdBreak(
            id: "mid", start: 30, end: 45, contentStart: 20, contentResume: 35,
            skipControlOffset: 5, restrictJump: true))
        XCTAssertFalse(try player.setServerGuidedAdBreaks([
            LuxServerGuidedAdBreak(id: "back", contentStart: 5, duration: 5, resumeOffset: -1),
        ]))
        XCTAssertEqual(try player.adBreaks.count, 2)
        XCTAssertTrue(try player.setServerGuidedAdBreaks([]))
        XCTAssertTrue(try player.adBreaks.isEmpty)
    }

    @MainActor
    func testSharedAdTimelinesReportTheirBreakTables() throws {
        for timeline in AdTimelineCases.all {
            let player = try LuxPlayer()
            let accepted: Bool
            switch timeline.breaks {
            case .stitched(let breaks):
                accepted = try player.setStitchedAdBreaks(breaks)
            case .serverGuided(let breaks):
                accepted = try player.setServerGuidedAdBreaks(breaks)
            case .clientSide(let breaks):
                accepted = try player.setClientSideAdBreaks(breaks)
            }
            XCTAssertTrue(accepted, timeline.name)
            XCTAssertEqual(try player.adBreaks, timeline.expected, timeline.name)
        }
    }

    @MainActor
    func testClientSideAdBreaksReportTheBreakThatPlays() throws {
        let player = try LuxPlayer()
        XCTAssertTrue(try player.setClientSideAdBreaks([
            LuxClientSideAdBreak(id: "post", contentStart: .infinity),
            LuxClientSideAdBreak(id: "pre", contentStart: 0),
        ]))
        XCTAssertEqual(try player.adBreaks.map(\.id), ["pre", "post"])
        XCTAssertNil(try player.currentAdBreak)
        XCTAssertTrue(try player.reportClientSideAdBreak("pre", at: 2.5))
        XCTAssertEqual(try player.currentAdBreak?.id, "pre")
        XCTAssertEqual(try player.currentAdBreakTime, 2.5)
        XCTAssertFalse(try player.reportClientSideAdBreak("mid", at: 1))
        try player.endClientSideAdBreak()
        XCTAssertNil(try player.currentAdBreak)
        XCTAssertFalse(try player.setClientSideAdBreaks([
            LuxClientSideAdBreak(id: "a", contentStart: 5),
            LuxClientSideAdBreak(id: "a", contentStart: 10),
        ]))
        XCTAssertEqual(try player.adBreaks.count, 2)
    }

    @MainActor
    func testRefusedPlaybackRateReachesAdRestrictionSubscribers() async throws {
        let player = try LuxPlayer()
        XCTAssertTrue(try player.setStitchedAdBreaks([
            LuxStitchedAdBreak(id: "pre", start: 0, duration: 15, restrictSkip: true),
        ]))
        var iterator = player.adRestrictions.makeAsyncIterator()
        XCTAssertThrowsError(try player.setPlaybackRate(2)) {
            XCTAssertEqual($0 as? LuxError, .invalidArgument)
        }
        XCTAssertEqual(try player.playbackRate, 1)
        player.drainEvents()
        let restriction = await iterator.next()
        XCTAssertEqual(restriction, LuxAdRestriction(kind: .playbackRate, breakId: "pre", requested: 2))
        try player.close()
        let finished = await iterator.next()
        XCTAssertNil(finished)
    }

    @MainActor
    func testTimedMetadataStreamsFinishOnClose() async throws {
        let player = try LuxPlayer()
        var first = player.timedMetadata.makeAsyncIterator()
        var second = player.timedMetadata.makeAsyncIterator()
        player.drainEvents()
        try player.close()
        let firstFinished = await first.next()
        let secondFinished = await second.next()
        XCTAssertNil(firstFinished)
        XCTAssertNil(secondFinished)
        var closed = player.timedMetadata.makeAsyncIterator()
        let closedFinished = await closed.next()
        XCTAssertNil(closedFinished)
    }

    @MainActor
    func testEventsFinishOnCloseAndAfterDestruction() async throws {
        var player: LuxPlayer? = try LuxPlayer()
        let stream = try XCTUnwrap(player).events
        player = nil
        var iterator = stream.makeAsyncIterator()
        let event = await iterator.next()
        XCTAssertNil(event)

        let closedPlayer = try LuxPlayer()
        let openStream = closedPlayer.events
        try closedPlayer.close()
        var openIterator = openStream.makeAsyncIterator()
        let finalEvent = await openIterator.next()
        XCTAssertNil(finalEvent)
        var closedIterator = closedPlayer.events.makeAsyncIterator()
        let closedEvent = await closedIterator.next()
        XCTAssertNil(closedEvent)
    }
}
