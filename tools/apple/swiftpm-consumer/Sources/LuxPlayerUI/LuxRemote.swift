import Foundation
import LuxConsumer

public enum LuxRemoteCommand: Sendable, Equatable {
    case playPause
    case move(LuxUIDirection)
    case select
    case exit
}

@MainActor
public protocol LuxRemoteTarget: AnyObject {
    var viewModel: LuxUIViewModel { get }
    func send(_ intent: LuxUIIntent)
    func nowMicroseconds() -> Int64
}

extension LuxUIModel: LuxRemoteTarget {}

public typealias LuxRemoteSchedule =
    @MainActor (_ delay: Duration, _ action: @escaping @MainActor () -> Void) -> @MainActor () -> Void

@MainActor
public final class LuxRemoteController {
    public static let defaultCommitDelay = Duration.milliseconds(700)
    public static let defaultSeekStepMicroseconds: Int64 = 10_000_000
    static let seekRepeatInterval = Duration.milliseconds(250)

    public static let taskSchedule: LuxRemoteSchedule = { delay, action in
        let task = Task { @MainActor in
            try? await Task.sleep(for: delay)
            guard !Task.isCancelled else { return }
            action()
        }
        return { task.cancel() }
    }

    private let target: any LuxRemoteTarget
    private let seekStepMicroseconds: @MainActor () -> Int64
    private let commitDelay: Duration
    private let schedule: LuxRemoteSchedule
    private var cancelCommit: (@MainActor () -> Void)?
    private var previewMicroseconds: Int64?
    private var cancelRepeat: (@MainActor () -> Void)?
    private var isHoldingSeek = false

    public var isPreviewingSeek: Bool { previewMicroseconds != nil }

    public init(
        target: any LuxRemoteTarget,
        seekStepMicroseconds: @escaping @MainActor () -> Int64 = { LuxRemoteController.defaultSeekStepMicroseconds },
        commitDelay: Duration = LuxRemoteController.defaultCommitDelay,
        schedule: @escaping LuxRemoteSchedule = LuxRemoteController.taskSchedule
    ) {
        self.target = target
        self.seekStepMicroseconds = seekStepMicroseconds
        self.commitDelay = commitDelay
        self.schedule = schedule
    }

    public convenience init(
        model: LuxUIModel,
        player: LuxPlayer,
        commitDelay: Duration = LuxRemoteController.defaultCommitDelay,
        schedule: @escaping LuxRemoteSchedule = LuxRemoteController.taskSchedule
    ) {
        self.init(
            target: model,
            seekStepMicroseconds: {
                let milliseconds = (try? player.setting(for: "ui.tv.seek_step_ms")).flatMap { Int64($0) }
                return (milliseconds ?? 10_000) * 1000
            },
            commitDelay: commitDelay,
            schedule: schedule)
    }

    public func handle(_ command: LuxRemoteCommand) {
        switch command {
        case .playPause:
            commitSeekPreview()
            target.send(.togglePlay)
            if !target.viewModel.modes.chromeVisible {
                target.send(.showControls)
            }
        case .move(let direction):
            move(direction)
        case .select:
            if isPreviewingSeek {
                commitSeekPreview()
            } else {
                target.send(.activateFocused)
            }
        case .exit:
            if isPreviewingSeek {
                cancelSeekPreview()
            } else {
                target.send(.back)
            }
        }
    }

    public func commitSeekPreview() {
        guard isPreviewingSeek else { return }
        finishPreview()
        target.send(.scrubEnd)
    }

    public func cancelSeekPreview() {
        guard isPreviewingSeek else { return }
        finishPreview()
        target.send(.scrubCancel)
    }

    func beginSeekHold(_ direction: LuxUIDirection) {
        endSeekHold()
        guard direction == .left || direction == .right else { return }
        isHoldingSeek = true
        repeatSeek(direction)
    }

    func endSeekHold() {
        guard isHoldingSeek else { return }
        stopRepeating()
        if isPreviewingSeek {
            scheduleCommit()
        }
    }

    private func repeatSeek(_ direction: LuxUIDirection) {
        guard stepPreview(forward: isForward(direction)) else {
            endSeekHold()
            return
        }
        cancelRepeat = schedule(Self.seekRepeatInterval) { [weak self] in
            self?.repeatSeek(direction)
        }
    }

    private func stopRepeating() {
        cancelRepeat?()
        cancelRepeat = nil
        isHoldingSeek = false
    }

    private func scheduleCommit() {
        cancelCommit?()
        cancelCommit = schedule(commitDelay) { [weak self] in
            self?.commitSeekPreview()
        }
    }

    private func isForward(_ direction: LuxUIDirection) -> Bool {
        (direction == .right) != target.viewModel.modes.controlBarRightToLeft
    }

    private func finishPreview() {
        stopRepeating()
        cancelCommit?()
        cancelCommit = nil
        previewMicroseconds = nil
    }

    private func move(_ direction: LuxUIDirection) {
        if direction == .left || direction == .right, stepPreview(forward: isForward(direction)) {
            return
        }
        commitSeekPreview()
        target.send(.navigate(direction))
    }

    private func stepPreview(forward: Bool) -> Bool {
        let model = target.viewModel
        guard model.focus.target == "seek_bar", model.modes.chromeVisible, !model.menu.open,
              let control = model.control(named: "seek_bar"), control.visible, control.enabled,
              model.seekBar.durationKnown, model.seekBar.durationMicroseconds > 0
        else { return false }
        let duration = model.seekBar.durationMicroseconds
        let base = previewMicroseconds ?? model.seekBar.positionMicroseconds(at: target.nowMicroseconds())
        let step = max(1, seekStepMicroseconds())
        let next = max(0, min(duration, base + (forward ? step : -step)))
        let fraction = Double(next) / Double(duration)
        target.send(previewMicroseconds == nil ? .scrubBegin(fraction: fraction) : .scrubMove(fraction: fraction))
        previewMicroseconds = next
        if isHoldingSeek {
            cancelCommit?()
            cancelCommit = nil
        } else {
            scheduleCommit()
        }
        return true
    }
}
