import LuxConsumer
@testable import LuxPlayerUI
import XCTest

private func decode<T: Decodable>(_ type: T.Type, _ json: String) throws -> T {
    try JSONDecoder().decode(type, from: Data(json.utf8))
}

@MainActor
private final class FakeRemoteTarget: LuxRemoteTarget {
    var viewModel = LuxUIViewModel()
    var sent: [LuxUIIntent] = []
    var now: Int64 = 0

    func send(_ intent: LuxUIIntent) { sent.append(intent) }
    func nowMicroseconds() -> Int64 { now }

    func showSeekBar(
        focused: Bool = true, chrome: Bool = true, enabled: Bool = true, menuOpen: Bool = false,
        durationKnown: Bool = true, positionMicroseconds: Int64 = 50_000_000,
        rtl: Bool = false, controlBarRightToLeft: Bool = false
    ) throws {
        let control = """
            {"control_id":1,"name":"seek_bar","kind":"seek","role":"slider","slot":"progress","visible":true,
             "enabled":\(enabled),"focusable":true,"label_key":"control.seek","icon_token":"",
             "value_min":0,"value_max":1,"value_now":0.5}
            """
        viewModel.controls = try decode(LuxUIControls.self, "{\"version\":1,\"items\":[\(control)]}")
        viewModel.focus = LuxUIFocus(version: 1, target: focused ? "seek_bar" : nil, restore: "", edges: [])
        viewModel.menu = LuxUIMenu(version: 1, open: menuOpen, path: [], highlighted: 0, root: nil)
        viewModel.seekBar = try decode(
            LuxUISeekBar.self,
            """
            {"version":1,"playhead":{"position_us":\(positionMicroseconds),"rate":0.0,"anchor_us":0},
             "duration_us":\(durationKnown ? 100_000_000 : 0),"duration_known":\(durationKnown),"live":false,
             "at_live_edge":false,"window_us":[0,100000000],"buffered_us":[],"ad_markers":[],"scrub":null}
            """)
        viewModel.modes = try decode(
            LuxUIModes.self,
            """
            {"version":1,"phase":"playing","spinner":false,"error":null,"chrome_visible":\(chrome),
             "ad":{"active":false,"owner":"ui","skip":"not_skippable","phase":"loading","provider_owns_skip":false,
                   "show_countdown":false,"show_pod_position":false,"countdown_seconds":0,"pod_index":0,"pod_size":0},
             "presentation":"fullscreen",
             "pip":{"suspended":false,"held":false,"restore":"inline","captions_mirrored":false},
             "layout":"tv","rtl":\(rtl),"control_bar_rtl":\(controlBarRightToLeft)}
            """)
    }
}

@MainActor
private final class ManualScheduler {
    private var pending: [Int: (delay: Duration, action: @MainActor () -> Void)] = [:]
    private var next = 0
    private(set) var delays: [Duration] = []

    var pendingCount: Int { pending.count }

    var schedule: LuxRemoteSchedule {
        { [self] delay, action in
            let id = next
            next += 1
            delays.append(delay)
            pending[id] = (delay, action)
            return { [self] in pending[id] = nil }
        }
    }

    var pendingDelays: [Duration] { pending.values.map(\.delay) }

    func fire() {
        let entries = pending.values
        pending.removeAll()
        for entry in entries { entry.action() }
    }
}

@MainActor
final class LuxRemoteControllerTests: XCTestCase {
    private func make(step: Int64 = 10_000_000) throws -> (FakeRemoteTarget, ManualScheduler, LuxRemoteController) {
        let target = FakeRemoteTarget()
        try target.showSeekBar()
        let scheduler = ManualScheduler()
        let controller = LuxRemoteController(
            target: target, seekStepMicroseconds: { step }, commitDelay: .milliseconds(500),
            schedule: scheduler.schedule)
        return (target, scheduler, controller)
    }

    func testPlayPauseTogglesPlayback() throws {
        let (target, _, controller) = try make()
        controller.handle(.playPause)
        XCTAssertEqual(target.sent, [.togglePlay])
    }

    func testHoldingRightStepsTheTargetBeforeTheSeekCommits() throws {
        let (target, scheduler, controller) = try make()
        controller.handle(.move(.right))
        controller.handle(.move(.right))
        controller.handle(.move(.right))
        XCTAssertEqual(
            target.sent, [.scrubBegin(fraction: 0.6), .scrubMove(fraction: 0.7), .scrubMove(fraction: 0.8)])
        XCTAssertTrue(controller.isPreviewingSeek)
        XCTAssertEqual(scheduler.pendingCount, 1)
        scheduler.fire()
        XCTAssertEqual(target.sent.last, .scrubEnd)
        XCTAssertFalse(controller.isPreviewingSeek)
        XCTAssertEqual(scheduler.delays, Array(repeating: .milliseconds(500), count: 3))
    }

    func testAHeldButtonRepeatsTheStepAndCommitsOnlyAfterRelease() throws {
        let (target, scheduler, controller) = try make()
        controller.beginSeekHold(.right)
        XCTAssertEqual(scheduler.pendingDelays, [.milliseconds(250)])
        scheduler.fire()
        scheduler.fire()
        XCTAssertEqual(
            target.sent, [.scrubBegin(fraction: 0.6), .scrubMove(fraction: 0.7), .scrubMove(fraction: 0.8)])
        XCTAssertTrue(controller.isPreviewingSeek)
        controller.endSeekHold()
        XCTAssertEqual(scheduler.pendingDelays, [.milliseconds(500)])
        scheduler.fire()
        XCTAssertEqual(target.sent.last, .scrubEnd)
        XCTAssertEqual(target.sent.count, 4)
        XCTAssertFalse(controller.isPreviewingSeek)
        XCTAssertEqual(scheduler.pendingCount, 0)
    }

    func testAHoldContinuesFromThePressThatStartedItAndKeepsThePreviewOpen() throws {
        let (target, scheduler, controller) = try make()
        controller.handle(.move(.left))
        controller.beginSeekHold(.left)
        XCTAssertEqual(target.sent, [.scrubBegin(fraction: 0.4), .scrubMove(fraction: 0.3)])
        XCTAssertEqual(scheduler.pendingDelays, [.milliseconds(250)])
    }

    func testBackDuringAHoldCancelsThePreviewAndStopsRepeating() throws {
        let (target, scheduler, controller) = try make()
        controller.beginSeekHold(.right)
        controller.handle(.exit)
        controller.endSeekHold()
        XCTAssertEqual(target.sent, [.scrubBegin(fraction: 0.6), .scrubCancel])
        XCTAssertEqual(scheduler.pendingCount, 0)
    }

    func testAHoldStopsAndCommitsWhenTheScrubberLosesFocus() throws {
        let (target, scheduler, controller) = try make()
        controller.beginSeekHold(.right)
        try target.showSeekBar(focused: false)
        scheduler.fire()
        XCTAssertEqual(scheduler.pendingDelays, [.milliseconds(500)])
        scheduler.fire()
        XCTAssertEqual(target.sent, [.scrubBegin(fraction: 0.6), .scrubEnd])
        XCTAssertEqual(scheduler.pendingCount, 0)
    }

    func testAHoldOutsideTheScrubberDoesNothing() throws {
        let (target, scheduler, controller) = try make()
        controller.beginSeekHold(.up)
        try target.showSeekBar(focused: false)
        controller.beginSeekHold(.right)
        controller.endSeekHold()
        XCTAssertEqual(target.sent, [])
        XCTAssertEqual(scheduler.pendingCount, 0)
    }

    func testRemoteSeekFollowsTheControlBarDirectionInBothRightToLeftModes() throws {
        for mirrored in [true, false] {
            let (target, _, controller) = try make()
            try target.showSeekBar(rtl: true, controlBarRightToLeft: mirrored)
            controller.handle(.move(.left))
            controller.handle(.move(.right))
            XCTAssertEqual(target.sent, [.scrubBegin(fraction: mirrored ? 0.6 : 0.4), .scrubMove(fraction: 0.5)])
        }
    }

    func testLeftStepsBackwardsAndClampsAtTheStart() throws {
        let (target, _, controller) = try make(step: 30_000_000)
        controller.handle(.move(.left))
        controller.handle(.move(.left))
        XCTAssertEqual(target.sent, [.scrubBegin(fraction: 0.2), .scrubMove(fraction: 0.0)])
    }

    func testStepsClampAtTheDuration() throws {
        let (target, _, controller) = try make(step: 80_000_000)
        controller.handle(.move(.right))
        XCTAssertEqual(target.sent, [.scrubBegin(fraction: 1.0)])
    }

    func testSelectCommitsThePreviewImmediately() throws {
        let (target, scheduler, controller) = try make()
        controller.handle(.move(.right))
        controller.handle(.select)
        XCTAssertEqual(target.sent.last, .scrubEnd)
        XCTAssertEqual(scheduler.pendingCount, 0)
        controller.handle(.select)
        XCTAssertEqual(target.sent.last, .activateFocused)
    }

    func testExitCancelsAPreviewBeforeGoingBack() throws {
        let (target, scheduler, controller) = try make()
        controller.handle(.move(.right))
        controller.handle(.exit)
        XCTAssertEqual(target.sent.last, .scrubCancel)
        XCTAssertEqual(scheduler.pendingCount, 0)
        controller.handle(.exit)
        XCTAssertEqual(target.sent.last, .back)
    }

    func testUpAndDownNavigateAndCommitAPendingPreview() throws {
        let (target, _, controller) = try make()
        controller.handle(.move(.right))
        controller.handle(.move(.down))
        XCTAssertEqual(target.sent.suffix(2), [.scrubEnd, .navigate(.down)])
    }

    func testPlayPauseWithAHiddenOverlayAlsoShowsIt() throws {
        let (target, _, controller) = try make()
        try target.showSeekBar(chrome: false)
        controller.handle(.playPause)
        XCTAssertEqual(target.sent, [.togglePlay, .showControls])
    }

    func testPlayPauseCommitsAPendingPreviewFirst() throws {
        let (target, _, controller) = try make()
        controller.handle(.move(.right))
        controller.handle(.playPause)
        XCTAssertEqual(target.sent.suffix(2), [.scrubEnd, .togglePlay])
    }

    func testArrowsOutsideTheScrubberNavigateInstead() throws {
        let target = FakeRemoteTarget()
        try target.showSeekBar(focused: false)
        let controller = LuxRemoteController(target: target, schedule: ManualScheduler().schedule)
        controller.handle(.move(.right))
        XCTAssertEqual(target.sent, [.navigate(.right)])
    }

    func testNoPreviewWhileTheMenuIsOpenOrTheChromeIsHidden() throws {
        let target = FakeRemoteTarget()
        let controller = LuxRemoteController(target: target, schedule: ManualScheduler().schedule)
        try target.showSeekBar(menuOpen: true)
        controller.handle(.move(.left))
        try target.showSeekBar(chrome: false)
        controller.handle(.move(.left))
        XCTAssertEqual(target.sent, [.navigate(.left), .navigate(.left)])
    }

    func testNoPreviewOnADisabledScrubberOrUnknownDuration() throws {
        let target = FakeRemoteTarget()
        let controller = LuxRemoteController(target: target, schedule: ManualScheduler().schedule)
        try target.showSeekBar(enabled: false)
        controller.handle(.move(.right))
        try target.showSeekBar(durationKnown: false)
        controller.handle(.move(.right))
        XCTAssertEqual(target.sent, [.navigate(.right), .navigate(.right)])
        XCTAssertFalse(controller.isPreviewingSeek)
    }

    func testThePreviewIsRelativeToTheLivePlayhead() throws {
        let (target, _, controller) = try make()
        try target.showSeekBar(positionMicroseconds: 20_000_000)
        controller.handle(.move(.right))
        XCTAssertEqual(target.sent, [.scrubBegin(fraction: 0.3)])
    }

    func testTheDefaultStepIsTenSeconds() {
        XCTAssertEqual(LuxRemoteController.defaultSeekStepMicroseconds, 10_000_000)
    }
}

@MainActor
final class LuxRemoteMachineTests: XCTestCase {
    private func make() throws -> (LuxPlayer, LuxUIModel, LuxRemoteController) {
        let player = try LuxPlayer()
        let ui = try LuxUI(player: player, layout: .tv, rightToLeft: false)
        let model = LuxUIModel(ui: ui, messages: LuxUIMessages(locale: Locale(identifier: "en")))
        return (player, model, LuxRemoteController(model: model, player: player))
    }

    func testTheSeekStepComesFromTheTelevisionSetting() throws {
        let player = try LuxPlayer()
        XCTAssertEqual(try player.setting(for: "ui.tv.seek_step_ms"), "10000")
    }

    func testBackClosesAMenuThenHidesTheOverlayThenLeavesThePlayer() throws {
        let (player, model, remote) = try make()
        var effects: [LuxUIEffect] = []
        model.effectHandler = { effects.append($0) }
        model.send(.showControls)
        XCTAssertTrue(model.viewModel.modes.chromeVisible)
        model.send(.openMenu)
        XCTAssertTrue(model.viewModel.menu.open)

        remote.handle(.exit)
        XCTAssertFalse(model.viewModel.menu.open)
        XCTAssertTrue(model.viewModel.modes.chromeVisible)
        XCTAssertTrue(effects.isEmpty)

        remote.handle(.exit)
        XCTAssertFalse(model.viewModel.modes.chromeVisible)
        XCTAssertTrue(effects.isEmpty)

        remote.handle(.exit)
        XCTAssertEqual(effects, [.backToApp])
        withExtendedLifetime(player) {}
    }

    func testEveryFocusTargetIsVisibleAndEnabled() throws {
        let (player, model, _) = try make()
        model.send(.showControls)
        model.send(.focusChrome)
        var visited: [String] = []
        for _ in 0..<model.viewModel.controls.items.count * 2 {
            let name = try XCTUnwrap(model.viewModel.focus.target)
            let control = try XCTUnwrap(model.viewModel.control(named: name))
            XCTAssertTrue(control.isFocusTarget, name)
            visited.append(name)
            model.send(.focusTraverse(backward: false))
        }
        let expected = Set(model.viewModel.controls.items.filter(\.isFocusTarget).map(\.name))
        XCTAssertFalse(expected.isEmpty)
        XCTAssertEqual(Set(visited), expected)
        for item in model.viewModel.controls.items where !item.visible || !item.enabled {
            XCTAssertFalse(visited.contains(item.name), item.name)
        }
        withExtendedLifetime(player) {}
    }

    func testDirectionalFocusReachesEveryVisibleControl() throws {
        let (player, model, remote) = try make()
        model.send(.showControls)
        model.send(.focusChrome)
        var reached = Set<String>()
        for _ in 0..<64 {
            if let name = model.viewModel.focus.target { reached.insert(name) }
            remote.handle(.move(.right))
            if let name = model.viewModel.focus.target { reached.insert(name) }
            remote.handle(.move(.down))
            remote.handle(.move(.up))
        }
        let expected = model.viewModel.controls.items.filter(\.isFocusTarget).map(\.name)
        XCTAssertFalse(expected.isEmpty)
        for name in expected {
            XCTAssertTrue(reached.contains(name), name)
        }
        withExtendedLifetime(player) {}
    }

    func testAnyRemoteInputShowsAHiddenOverlay() throws {
        let commands: [LuxRemoteCommand] = [.move(.down), .move(.left), .move(.up), .select, .playPause]
        for command in commands {
            let (player, model, remote) = try make()
            model.send(.hideControls)
            XCTAssertFalse(model.viewModel.modes.chromeVisible)
            remote.handle(command)
            XCTAssertTrue(model.viewModel.modes.chromeVisible, "\(command)")
            withExtendedLifetime(player) {}
        }
    }
}
