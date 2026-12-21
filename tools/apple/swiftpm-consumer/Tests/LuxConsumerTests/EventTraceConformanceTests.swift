import Lux
import LuxConformance
import LuxConsumer
import XCTest

private struct ConformanceFailure: Error, CustomStringConvertible {
    let action: String
    let status: Int32

    var description: String {
        "conformance step \(action) returned status \(status)"
    }
}

@MainActor
private final class ConformanceDriver {
    private var driver: lux_conformance_driver = 0

    init() throws {
        try Self.check(lux_conformance_driver_create(&driver), "create")
    }

    func attach(_ player: LuxPlayer) throws {
        try Self.check(lux_conformance_driver_attach(driver, player.rawHandle), "attach")
    }

    func step(_ action: String, _ argument: Double = 0) throws {
        let bytes = Array(action.utf8)
        let status = bytes.withUnsafeBufferPointer { buffer in
            lux_conformance_driver_step(driver, buffer.baseAddress, buffer.count, argument)
        }
        try Self.check(status, action)
    }

    func close() {
        guard driver != 0 else { return }
        _ = lux_conformance_driver_destroy(driver)
        driver = 0
    }

    private static func check(_ status: Int32, _ action: String) throws {
        guard status == LUX_STATUS_OK else {
            throw ConformanceFailure(action: action, status: status)
        }
    }
}

@MainActor
private final class PlayLog {
    var step = 0
    var finished: [(step: Int, outcome: String)] = []
}

@MainActor
private final class ConformanceHarness {
    static let source = "https://example.test/media.mp4"

    let driver: ConformanceDriver
    let player: LuxPlayer
    private let log = PlayLog()
    private let finishedPlays: AsyncStream<Void>
    private let finishedPlay: AsyncStream<Void>.Continuation
    private var plays: [Task<String, Never>] = []

    static func make() throws -> ConformanceHarness {
        let driver = try ConformanceDriver()
        do {
            let player = try LuxPlayer()
            try driver.attach(player)
            return ConformanceHarness(driver: driver, player: player)
        } catch {
            driver.close()
            throw error
        }
    }

    private init(driver: ConformanceDriver, player: LuxPlayer) {
        self.driver = driver
        self.player = player
        (finishedPlays, finishedPlay) = AsyncStream<Void>.makeStream()
    }

    @discardableResult
    func startPlay() async -> Task<String, Never> {
        let player = self.player
        let log = self.log
        let finishedPlay = self.finishedPlay
        var created: Task<String, Never>?
        await withCheckedContinuation { (started: CheckedContinuation<Void, Never>) in
            created = Task { @MainActor in
                started.resume()
                let outcome: String
                do {
                    try await player.play()
                    outcome = "result:ok"
                } catch is LuxPlayError {
                    outcome = "result:rejected"
                } catch is CancellationError {
                    outcome = "result:cancelled"
                } catch {
                    outcome = "result:\(error)"
                }
                log.finished.append((log.step, outcome))
                finishedPlay.yield()
                return outcome
            }
        }
        let task = created!
        plays.append(task)
        return task
    }

    func run(_ step: EventTraceStep) async throws {
        switch step.action {
        case "set_src":
            try driver.step(step.action, step.argument)
            try player.setSource(Self.source)
        case "set_src_empty":
            try player.setSource("")
        case "open", "fail_open", "preroll", "presenting", "complete_seek", "advance":
            try driver.step(step.action, step.argument)
        case "play":
            await startPlay()
        case "pause":
            try player.pause()
        case "seek":
            try driver.step(step.action)
            try player.setCurrentTime(step.argument)
        case "finish_playback":
            try player.setPreload(.auto)
            try driver.step(step.action)
        case "load":
            try player.load()
        case "set_rate":
            try player.setPlaybackRate(step.argument)
        case "set_volume":
            try player.setVolume(step.argument)
        case "set_muted":
            try player.setMuted(step.argument != 0)
        case "set_loop":
            try player.setLoop(step.argument != 0)
        case "set_autoplay":
            try player.setAutoplay(step.argument != 0)
        case "observe":
            break
        default:
            throw ConformanceFailure(action: step.action, status: LUX_STATUS_INVALID_ARGUMENT)
        }
    }

    func finishStep(expectingResults count: Int) async -> [String] {
        player.drainEvents()
        if count > 0 {
            let completions = finishedPlays
            await withTaskGroup(of: Void.self) { group in
                group.addTask {
                    var iterator = completions.makeAsyncIterator()
                    for _ in 0..<count {
                        _ = await iterator.next()
                    }
                }
                group.addTask { try? await Task.sleep(for: .seconds(2)) }
                _ = await group.next()
                group.cancelAll()
            }
        }
        await Task.yield()
        let outcomes = log.finished.filter { $0.step == log.step }.map(\.outcome)
        log.step += 1
        return outcomes
    }

    func finish() async {
        try? player.close()
        driver.close()
        for play in plays {
            _ = await play.value
        }
    }
}

private func traceName(_ event: LuxEvent) -> String? {
    switch event {
    case .loadStart: "loadstart"
    case .progress: "progress"
    case .suspend: "suspend"
    case .abort: "abort"
    case .error: "error"
    case .emptied: "emptied"
    case .stalled: "stalled"
    case .loadedMetadata: "loadedmetadata"
    case .loadedData: "loadeddata"
    case .canPlay: "canplay"
    case .canPlayThrough: "canplaythrough"
    case .playing: "playing"
    case .waiting: "waiting"
    case .seeking: "seeking"
    case .seeked: "seeked"
    case .ended: "ended"
    case .durationChange: "durationchange"
    case .timeUpdate: "timeupdate"
    case .play: "play"
    case .pause: "pause"
    case .rateChange: "ratechange"
    case .resize: "resize"
    case .volumeChange: "volumechange"
    case .warning: "warning"
    default: nil
    }
}

private func isResult(_ name: String) -> Bool {
    name.hasPrefix("result:")
}

final class EventTraceConformanceTests: XCTestCase {
    @MainActor
    func testSharedEventTracesReplayThroughTheSwiftAPI() async throws {
        XCTAssertGreaterThanOrEqual(EventTraceCases.all.count, 8)
        for trace in EventTraceCases.all {
            let harness = try ConformanceHarness.make()
            var streams: [AsyncStream<LuxEvent>] = []
            var results: [[String]] = []
            do {
                for step in trace.steps {
                    streams.append(harness.player.events)
                    try await harness.run(step)
                    let expected = step.expected.filter(isResult).count
                    results.append(await harness.finishStep(expectingResults: expected))
                }
            } catch {
                await harness.finish()
                throw error
            }
            await harness.finish()
            var delivered: [[String]] = []
            for stream in streams {
                var names: [String] = []
                for await event in stream {
                    if let name = traceName(event) {
                        names.append(name)
                    }
                }
                delivered.append(names)
            }
            for (index, step) in trace.steps.enumerated() {
                let later = index + 1 < delivered.count ? delivered[index + 1].count : 0
                var events = Array(delivered[index].dropLast(later))
                events.removeAll { trace.ignored.contains($0) }
                let label = "\(trace.name) step \(index + 1) (\(step.action))"
                XCTAssertEqual(events, step.expected.filter { !isResult($0) }, "\(label) events")
                XCTAssertEqual(results[index], step.expected.filter(isResult), "\(label) play results")
            }
        }
    }

    @MainActor
    private func playRejections(
        on harness: ConformanceHarness,
        count: Int = 1,
        after reject: (() throws -> Void)? = nil
    ) async throws -> [LuxPlayError] {
        let player = harness.player
        var rejections: [LuxPlayError] = []
        let started = expectation(description: "play requested")
        let completed = expectation(description: "play completed")
        started.expectedFulfillmentCount = count
        completed.expectedFulfillmentCount = count
        let plays = (0..<count).map { _ in
            Task { @MainActor in
                started.fulfill()
                defer { completed.fulfill() }
                do {
                    try await player.play()
                    XCTFail("Expected play to throw")
                } catch let error as LuxPlayError {
                    rejections.append(error)
                } catch {
                    XCTFail("Expected a play error, got \(error)")
                }
            }
        }
        defer { plays.forEach { $0.cancel() } }
        await fulfillment(of: [started], timeout: 2)
        if let reject {
            XCTAssertFalse(try player.isPaused)
            try reject()
        }
        player.drainEvents()
        await fulfillment(of: [completed], timeout: 2)
        return rejections
    }

    @MainActor
    func testPlayThrowsTheReasonWhenPauseRejectsIt() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        try harness.driver.step("open")
        let rejections = try await playRejections(on: harness) {
            try harness.player.pause()
        }
        XCTAssertEqual(rejections, [LuxPlayError(reason: .aborted)])
        await harness.finish()
    }

    @MainActor
    func testPlayThrowsTheCauseAsAMediaErrorWhenTheSourceFailsToOpen() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        let rejections = try await playRejections(on: harness) {
            try harness.driver.step("fail_open")
        }
        let cause = LuxMediaError(code: 2, message: "LUX-1002: Network request denied")
        XCTAssertEqual(rejections, [LuxPlayError(reason: .notSupported, mediaError: cause)])
        XCTAssertEqual(try harness.player.mediaError()?.code, 4)
        await harness.finish()
    }

    @MainActor
    func testFatalDecodeErrorRejectsEveryPlayWaitingForPresentation() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        try harness.driver.step("open")
        XCTAssertGreaterThan(try harness.player.readyState, 0)
        let rejections = try await playRejections(on: harness, count: 2) {
            try harness.driver.step("decode_error")
        }
        let cause = LuxMediaError(code: 3, message: "LUX-3001: Media data is corrupt")
        let expected = LuxPlayError(reason: .notSupported, mediaError: cause)
        XCTAssertEqual(rejections, [expected, expected])
        await harness.finish()
    }

    @MainActor
    func testPlaybackThatStartedBeforeAFatalErrorStillReturnsSuccessfully() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        try harness.driver.step("open")
        await harness.startPlay()
        try harness.driver.step("preroll")
        try harness.driver.step("presenting")
        try harness.driver.step("decode_error")
        let outcomes = await harness.finishStep(expectingResults: 1)
        XCTAssertEqual(outcomes, ["result:ok"])
        XCTAssertEqual(try harness.player.mediaError()?.code, 3)
        await harness.finish()
    }

    @MainActor
    func testPlayAfterTheFatalEventWasDrainedThrowsTheCurrentMediaError() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        try harness.driver.step("open")
        try harness.driver.step("decode_error")
        harness.player.drainEvents()
        let rejections = try await playRejections(on: harness)
        let cause = LuxMediaError(code: 3, message: "LUX-3001: Media data is corrupt")
        XCTAssertEqual(rejections, [LuxPlayError(reason: .notSupported, mediaError: cause)])
        await harness.finish()
    }

    @MainActor
    func testReplacingAFailedSourcePreservesEachPlaysOutcome() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        try harness.driver.step("open")
        let rejections = try await playRejections(on: harness) {
            try harness.driver.step("decode_error")
            try harness.driver.step("set_src", 3000)
            try harness.player.setSource("https://example.test/replacement.mp4")
        }
        let cause = LuxMediaError(code: 3, message: "LUX-3001: Media data is corrupt")
        XCTAssertEqual(rejections, [LuxPlayError(reason: .notSupported, mediaError: cause)])
        try harness.driver.step("open")
        await harness.startPlay()
        try harness.driver.step("preroll")
        try harness.driver.step("presenting")
        let outcomes = await harness.finishStep(expectingResults: 1)
        XCTAssertEqual(outcomes, ["result:ok"])
        await harness.finish()
    }

    @MainActor
    func testClosingThePlayerRejectsAPendingPlay() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        let play = await harness.startPlay()
        try harness.player.close()
        let outcome = await play.value
        XCTAssertEqual(outcome, "result:rejected")
        await harness.finish()
    }

    @MainActor
    func testClosingThePlayerPreservesAnAlreadyQueuedPlaySuccess() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        try harness.driver.step("open")
        let play = await harness.startPlay()
        try harness.driver.step("preroll")
        try harness.driver.step("presenting")
        try harness.player.close()
        let outcome = await play.value
        XCTAssertEqual(outcome, "result:ok")
        await harness.finish()
    }

    @MainActor
    func testCancellingTheWaitLeavesThePlayRequestInPlace() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        let play = await harness.startPlay()
        play.cancel()
        let outcome = await play.value
        XCTAssertEqual(outcome, "result:cancelled")
        XCTAssertFalse(try harness.player.isPaused)
        await harness.finish()
    }

    @MainActor
    func testCancellingTheWaitBeforeClosingThePlayerThrowsCancellationError() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        try harness.player.setSource(ConformanceHarness.source)
        let play = await harness.startPlay()
        play.cancel()
        try harness.player.close()
        let outcome = await play.value
        XCTAssertEqual(outcome, "result:cancelled")
        await harness.finish()
    }

    @MainActor
    func testPlayOnAClosedPlayerThrowsInvalidHandle() async throws {
        let player = try LuxPlayer()
        try player.close()
        do {
            try await player.play()
            XCTFail("Expected play to throw")
        } catch {
            XCTAssertEqual(error as? LuxError, .invalidHandle)
        }
    }

    @MainActor
    func testAnEmptySourceIsAcceptedAndFailsAsAMediaElementDoes() throws {
        let player = try LuxPlayer()
        try player.setSource("")
        XCTAssertEqual(try player.source, "")
        try player.close()
    }
}
