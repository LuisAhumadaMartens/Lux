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
private final class LoadProbe {
    var outcome: String?
    var task: Task<Void, Never>?

    func cancel() {
        task?.cancel()
    }

    func finish() async {
        await task?.value
    }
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

    func startLoad(_ source: String) async -> LoadProbe {
        let player = self.player
        let probe = LoadProbe()
        await withCheckedContinuation { (started: CheckedContinuation<Void, Never>) in
            probe.task = Task { @MainActor in
                started.resume()
                do {
                    try await player.load(source)
                    probe.outcome = "ok"
                } catch let error as LuxMediaError {
                    probe.outcome = "media:\(error.code)"
                } catch is CancellationError {
                    probe.outcome = "cancelled"
                } catch {
                    probe.outcome = "\(error)"
                }
            }
        }
        return probe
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
    func testLoadReturnsOnceTheMetadataIsLoaded() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        let load = await harness.startLoad(ConformanceHarness.source)
        harness.player.drainEvents()
        XCTAssertNil(load.outcome)
        XCTAssertEqual(try harness.player.source, ConformanceHarness.source)
        try harness.driver.step("open")
        harness.player.drainEvents()
        await load.finish()
        XCTAssertEqual(load.outcome, "ok")
        XCTAssertGreaterThan(try harness.player.readyState, 0)
        await harness.finish()
    }

    @MainActor
    func testLoadThrowsTheMediaErrorWhenTheSourceFailsToOpen() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        let load = await harness.startLoad(ConformanceHarness.source)
        try harness.driver.step("fail_open")
        harness.player.drainEvents()
        await load.finish()
        XCTAssertEqual(load.outcome, "media:4")
        await harness.finish()
    }

    @MainActor
    func testLoadingAnEmptySourceThrowsSourceNotSupported() async throws {
        let player = try LuxPlayer()
        do {
            try await player.load("")
            XCTFail("An empty source loaded")
        } catch let error as LuxMediaError {
            XCTAssertEqual(error.code, 4)
        }
        try player.close()
    }

    @MainActor
    func testANewLoadAbortsThePendingOneAndWaitsForItsOwnMetadata() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        let first = await harness.startLoad(ConformanceHarness.source)
        let second = await harness.startLoad("https://example.test/replacement.mp4")
        await first.finish()
        XCTAssertEqual(first.outcome, "media:1")
        XCTAssertNil(second.outcome)
        try harness.driver.step("open")
        harness.player.drainEvents()
        await second.finish()
        XCTAssertEqual(second.outcome, "ok")
        await harness.finish()
    }

    @MainActor
    func testSettingTheSourceAbortsAPendingLoad() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        let load = await harness.startLoad(ConformanceHarness.source)
        try harness.player.setSource("https://example.test/replacement.mp4")
        await load.finish()
        XCTAssertEqual(load.outcome, "media:1")
        await harness.finish()
    }

    @MainActor
    func testReloadingAbortsAPendingLoad() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        let load = await harness.startLoad(ConformanceHarness.source)
        try harness.player.load()
        await load.finish()
        XCTAssertEqual(load.outcome, "media:1")
        await harness.finish()
    }

    @MainActor
    func testALoadThatReachedMetadataSucceedsEvenIfReplacedBeforeItsEventsAreRead() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        let load = await harness.startLoad(ConformanceHarness.source)
        try harness.driver.step("open")
        try harness.player.setSource("https://example.test/replacement.mp4")
        await load.finish()
        XCTAssertEqual(load.outcome, "ok")
        await harness.finish()
    }

    @MainActor
    func testClosingThePlayerAbortsAPendingLoad() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        let load = await harness.startLoad(ConformanceHarness.source)
        try harness.player.close()
        await load.finish()
        XCTAssertEqual(load.outcome, "media:1")
        await harness.finish()
    }

    @MainActor
    func testCancellingTheWaitLeavesTheLoadRunning() async throws {
        let harness = try ConformanceHarness.make()
        try harness.driver.step("set_src", 3000)
        let load = await harness.startLoad(ConformanceHarness.source)
        load.cancel()
        await load.finish()
        XCTAssertEqual(load.outcome, "cancelled")
        try harness.driver.step("open")
        harness.player.drainEvents()
        XCTAssertGreaterThan(try harness.player.readyState, 0)
        await harness.finish()
    }

    @MainActor
    func testLoadWithoutPreloadReturnsWhenTheFetchIsSuspended() async throws {
        let harness = try ConformanceHarness.make()
        try harness.player.setPreload(.none)
        try harness.driver.step("set_src", 3000)
        let load = await harness.startLoad(ConformanceHarness.source)
        harness.player.drainEvents()
        await load.finish()
        XCTAssertEqual(load.outcome, "ok")
        XCTAssertEqual(try harness.player.readyState, 0)
        await harness.finish()
    }

    @MainActor
    func testLoadOnAClosedPlayerThrowsInvalidHandle() async throws {
        let player = try LuxPlayer()
        try player.close()
        do {
            try await player.load(ConformanceHarness.source)
            XCTFail("A closed player loaded")
        } catch let error as LuxError {
            XCTAssertEqual(error, .invalidHandle)
        }
    }

    @MainActor
    func testAudioAndVideoTracksAreReadAndSelectedAsValues() async throws {
        let harness = try ConformanceHarness.make()
        let player = harness.player
        XCTAssertEqual(try player.audioTracks, [])
        XCTAssertEqual(try player.videoTracks, [])
        try harness.driver.step("set_src", 3000)
        try player.setSource(ConformanceHarness.source)
        try harness.driver.step("open")
        player.drainEvents()
        let audio = try player.audioTracks
        XCTAssertEqual(audio.map(\.id), ["audio-en", "audio-es"])
        XCTAssertEqual(audio.map(\.kind), [.main, .alternative])
        XCTAssertEqual(audio.map(\.label), ["English", "Spanish"])
        XCTAssertEqual(audio.map(\.language), ["en", "es"])
        XCTAssertEqual(audio.map(\.isEnabled), [true, false])
        let video = try player.videoTracks
        XCTAssertEqual(video.map(\.id), ["video-low", "video-high"])
        XCTAssertEqual(video.map(\.kind), [.main, .alternative])
        XCTAssertEqual(video.map(\.label), ["360p", "720p"])
        XCTAssertEqual(video.map(\.language), ["", ""])
        XCTAssertEqual(video.map(\.isSelected), [true, false])
        XCTAssertEqual(video.map(\.height), [360, 720])
        XCTAssertEqual(video.map(\.bitrateBitsPerSecond), [500_000, 1_500_000])
        XCTAssertEqual(video.map(\.codec), ["avc1.64001f", "avc1.64001f"])
        XCTAssertFalse(try player.selectAudioTrack("missing"))
        XCTAssertFalse(try player.selectVideoTrack("missing"))
        XCTAssertTrue(try player.selectAudioTrack("audio-es"))
        XCTAssertEqual(try player.audioTracks.map(\.isEnabled), [false, true])
        XCTAssertTrue(try player.selectVideoTrack("video-high"))
        XCTAssertEqual(try player.videoTracks.map(\.isSelected), [false, true])
        XCTAssertTrue(try player.clearVideoTrackSelection())
        await harness.finish()
        XCTAssertThrowsError(try player.audioTracks) { error in
            XCTAssertEqual(error as? LuxError, .invalidHandle)
        }
    }

    @MainActor
    func testTextTracksAreReadAsValuesAndTheirModeIsSet() throws {
        let player = try LuxPlayer()
        XCTAssertEqual(try player.textTracks, [])
        try addTextTrack(to: player, kind: LUX_TEXT_TRACK_CAPTIONS, label: "English", language: "en")
        try addTextTrack(to: player, kind: LUX_TEXT_TRACK_SUBTITLES, label: "Español", language: "es")
        let added = try player.textTracks
        XCTAssertEqual(added.map(\.kind), [.captions, .subtitles])
        XCTAssertEqual(added.map(\.label), ["English", "Español"])
        XCTAssertEqual(added.map(\.language), ["en", "es"])
        XCTAssertEqual(added.map(\.mode), [.disabled, .disabled])
        try player.setTextTrackMode(.showing, at: 1)
        XCTAssertEqual(try player.textTracks.map(\.mode), [.disabled, .showing])
        try player.setTextTrackMode(.hidden, at: 0)
        XCTAssertEqual(try player.textTracks.map(\.mode), [.hidden, .showing])
        for index in [-1, 2] {
            XCTAssertThrowsError(try player.setTextTrackMode(.showing, at: index)) { error in
                XCTAssertEqual(error as? LuxError, .invalidArgument)
            }
        }
        XCTAssertThrowsError(try player.setTextTrackMode(.unknown(99), at: 0)) { error in
            XCTAssertEqual(error as? LuxError, .invalidArgument)
        }
        try player.close()
    }

    @MainActor
    func testStatisticsReportOnlyWhatThePlayerHasMeasured() async throws {
        let harness = try ConformanceHarness.make()
        let player = harness.player
        try harness.driver.step("set_src", 3000)
        try player.setSource(ConformanceHarness.source)
        try harness.driver.step("open")
        player.drainEvents()
        let statistics = try player.statistics
        XCTAssertEqual(statistics.unstableDebug.playbackPath, .pipeline)
        XCTAssertEqual(statistics.unstableDebug.playbackPathReason, .default)
        XCTAssertNil(statistics.unstableDebug.renditionCapHeight)
        XCTAssertNil(statistics.unstableDebug.renditionCapReason)
        XCTAssertNil(statistics.averageInitialStartupTime)
        XCTAssertNil(statistics.liveLatencyMilliseconds)
        await harness.finish()
        XCTAssertThrowsError(try player.statistics) { error in
            XCTAssertEqual(error as? LuxError, .invalidHandle)
        }
    }

    @MainActor
    private func addTextTrack(to player: LuxPlayer, kind: Int32, label: String, language: String) throws {
        var track: lux_track_handle = 0
        let status = label.withCString { labelBytes in
            language.withCString { languageBytes in
                lux_player_add_text_track(player.rawHandle, UInt32(kind), labelBytes, label.utf8.count,
                                          languageBytes, language.utf8.count, &track)
            }
        }
        XCTAssertEqual(status, LUX_STATUS_OK)
        XCTAssertEqual(lux_text_track_release(track), LUX_STATUS_OK)
    }

    @MainActor
    func testAnEmptySourceIsAcceptedAndFailsAsAMediaElementDoes() throws {
        let player = try LuxPlayer()
        try player.setSource("")
        XCTAssertEqual(try player.source, "")
        try player.close()
    }
}
