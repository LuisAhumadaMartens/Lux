import Foundation
import MediaPlayer
import UIKit

public struct LuxNowPlayingMetadata: Sendable, Equatable {
    public var title: String
    public var artist: String
    public var albumTitle: String
    public var artwork: UIImage?

    public init(title: String = "", artist: String = "", albumTitle: String = "", artwork: UIImage? = nil) {
        self.title = title
        self.artist = artist
        self.albumTitle = albumTitle
        self.artwork = artwork
    }
}

package struct LuxNowPlayingInfo: Equatable, Sendable {
    package var metadata: LuxNowPlayingMetadata
    package var elapsed: Double
    package var duration: Double?
    package var rate: Double
    package var live: Bool

    package init(metadata: LuxNowPlayingMetadata, elapsed: Double, duration: Double?, rate: Double, live: Bool) {
        self.metadata = metadata
        self.elapsed = elapsed
        self.duration = duration
        self.rate = rate
        self.live = live
    }
}

package struct LuxSystemCommandAvailability: Equatable, Sendable {
    package var transport = false
    package var skip = false
    package var changePosition = false
    package var skipInterval = 0.0

    package init(transport: Bool = false, skip: Bool = false, changePosition: Bool = false, skipInterval: Double = 0) {
        self.transport = transport
        self.skip = skip
        self.changePosition = changePosition
        self.skipInterval = skipInterval
    }
}

package enum LuxSystemCommand: Equatable, Sendable {
    case play
    case pause
    case togglePlayPause
    case skip(Double)
    case changePosition(Double)
}

package enum LuxSystemCommandStatus: Equatable, Sendable {
    case success
    case noActionableItem
    case commandFailed
}

@MainActor
package protocol LuxNowPlayingCenter: AnyObject {
    func attach(_ handler: @escaping @MainActor @Sendable (LuxSystemCommand) -> LuxSystemCommandStatus)
    func detach()
    func setAvailability(_ availability: LuxSystemCommandAvailability)
    func publish(_ info: LuxNowPlayingInfo)
    func clear()
}

package struct LuxNowPlayingOptions: Equatable, Sendable {
    package var enabled: Bool
    package var skipInterval: Double
    package var positionTolerance: Double

    package init(enabled: Bool = true, skipInterval: Double = 10, positionTolerance: Double = 0.25) {
        self.enabled = enabled
        self.skipInterval = skipInterval
        self.positionTolerance = positionTolerance
    }

    @MainActor
    static func read(from player: LuxPlayer) -> LuxNowPlayingOptions {
        var options = LuxNowPlayingOptions()
        if let enabled = try? player.setting(for: LuxSettings.uiNowPlayingEnabled) {
            options.enabled = enabled
        }
        if let step = try? player.setting(for: LuxSettings.uiControlsSeekStepMs) {
            options.skipInterval = Double(step) / 1000
        }
        if let interval = try? player.setting(for: LuxSettings.playerEventsTimeupdateIntervalMs) {
            options.positionTolerance = Double(interval) / 1000
        }
        return options
    }
}

@MainActor
public final class LuxNowPlaying {
    public var metadata: LuxNowPlayingMetadata {
        didSet {
            if metadata != oldValue {
                refresh()
            }
        }
    }

    private let transport: any LuxSystemTransport
    private let center: any LuxNowPlayingCenter
    private let options: @MainActor () -> LuxNowPlayingOptions
    private let clock: @MainActor () -> Double
    private var observation: Task<Void, Never>?
    private var attached = false
    private var invalidated = false
    private var availability = LuxSystemCommandAvailability()
    private var published: (info: LuxNowPlayingInfo, at: Double)?

    public convenience init(player: LuxPlayer, metadata: LuxNowPlayingMetadata = LuxNowPlayingMetadata()) {
        self.init(
            transport: LuxPlayerTransport(player: player),
            center: LuxSystemNowPlayingCenter(),
            metadata: metadata,
            options: { [weak player] in
                player.map { LuxNowPlayingOptions.read(from: $0) } ?? LuxNowPlayingOptions(enabled: false)
            },
            clock: { ProcessInfo.processInfo.systemUptime }
        )
        let events = player.events
        observation = Task { [weak self] in
            for await _ in events {
                guard let self else { return }
                self.refresh()
            }
            self?.invalidate()
        }
    }

    package init(
        transport: any LuxSystemTransport,
        center: any LuxNowPlayingCenter,
        metadata: LuxNowPlayingMetadata,
        options: @escaping @MainActor () -> LuxNowPlayingOptions,
        clock: @escaping @MainActor () -> Double
    ) {
        self.transport = transport
        self.center = center
        self.metadata = metadata
        self.options = options
        self.clock = clock
        refresh()
    }

    isolated deinit {
        invalidate()
    }

    public func invalidate() {
        guard !invalidated else { return }
        withdraw()
        invalidated = true
        observation?.cancel()
        observation = nil
    }

    package func refresh() {
        guard !invalidated else { return }
        let current = options()
        guard current.enabled else {
            withdraw()
            return
        }
        if !attached {
            attached = true
            center.attach { [weak self] command in
                self?.handle(command) ?? .noActionableItem
            }
            center.setAvailability(availability)
        }
        let snapshot = transport.snapshot()
        apply(Self.availability(for: snapshot, skipInterval: current.skipInterval))
        guard let snapshot else {
            clearPublication()
            return
        }
        publish(snapshot, tolerance: current.positionTolerance)
    }

    private func handle(_ command: LuxSystemCommand) -> LuxSystemCommandStatus {
        guard attached, let snapshot = transport.snapshot() else { return .noActionableItem }
        switch command {
        case .play:
            transport.play()
        case .pause:
            transport.pause()
        case .togglePlayPause:
            if snapshot.playing {
                transport.pause()
            } else {
                transport.play()
            }
        case .skip(let delta):
            guard delta.isFinite, let target = snapshot.seekTarget(snapshot.currentTime + delta) else {
                return .commandFailed
            }
            transport.seek(to: target)
        case .changePosition(let position):
            guard snapshot.knownDuration != nil, let target = snapshot.seekTarget(position) else {
                return .commandFailed
            }
            transport.seek(to: target)
        }
        return .success
    }

    private static func availability(
        for snapshot: LuxPlaybackSnapshot?,
        skipInterval: Double
    ) -> LuxSystemCommandAvailability {
        guard let snapshot else { return LuxSystemCommandAvailability() }
        return LuxSystemCommandAvailability(
            transport: true,
            skip: snapshot.canSeek,
            changePosition: snapshot.canSeek && snapshot.knownDuration != nil,
            skipInterval: skipInterval
        )
    }

    private func apply(_ next: LuxSystemCommandAvailability) {
        guard next != availability else { return }
        availability = next
        center.setAvailability(next)
    }

    private func publish(_ snapshot: LuxPlaybackSnapshot, tolerance: Double) {
        let now = clock()
        let info = LuxNowPlayingInfo(
            metadata: metadata,
            elapsed: max(0, snapshot.currentTime),
            duration: snapshot.knownDuration,
            rate: snapshot.advancing ? snapshot.playbackRate : 0,
            live: snapshot.isLive
        )
        if let published {
            var expected = published.info
            expected.elapsed += published.info.rate * (now - published.at)
            let drift = abs(info.elapsed - expected.elapsed)
            expected.elapsed = info.elapsed
            if expected == info && drift <= tolerance {
                return
            }
        }
        published = (info, now)
        center.publish(info)
    }

    private func clearPublication() {
        guard published != nil else { return }
        published = nil
        center.clear()
    }

    private func withdraw() {
        guard attached else { return }
        attached = false
        center.detach()
        availability = LuxSystemCommandAvailability()
        center.setAvailability(availability)
        clearPublication()
    }
}

@MainActor
package final class LuxSystemNowPlayingCenter: LuxNowPlayingCenter {
    private static weak var owner: LuxSystemNowPlayingCenter?
    private var targets: [(command: MPRemoteCommand, target: Any)] = []

    private var mayChangeTheSystem: Bool { Self.owner == nil || Self.owner === self }

    package init() {}

    package func attach(_ handler: @escaping @MainActor @Sendable (LuxSystemCommand) -> LuxSystemCommandStatus) {
        Self.owner = self
        let handler: @MainActor @Sendable (LuxSystemCommand) -> LuxSystemCommandStatus = { [weak self] command in
            guard let self, Self.owner === self else { return .noActionableItem }
            return handler(command)
        }
        let commands = MPRemoteCommandCenter.shared()
        register(commands.playCommand, handler) { _ in .play }
        register(commands.pauseCommand, handler) { _ in .pause }
        register(commands.togglePlayPauseCommand, handler) { _ in .togglePlayPause }
        register(commands.skipForwardCommand, handler) { event in
            (event as? MPSkipIntervalCommandEvent).map { .skip($0.interval) }
        }
        register(commands.skipBackwardCommand, handler) { event in
            (event as? MPSkipIntervalCommandEvent).map { .skip(-$0.interval) }
        }
        register(commands.changePlaybackPositionCommand, handler) { event in
            (event as? MPChangePlaybackPositionCommandEvent).map { .changePosition($0.positionTime) }
        }
    }

    package func detach() {
        for entry in targets {
            entry.command.removeTarget(entry.target)
        }
        targets.removeAll()
    }

    package func setAvailability(_ availability: LuxSystemCommandAvailability) {
        guard mayChangeTheSystem else { return }
        let commands = MPRemoteCommandCenter.shared()
        commands.playCommand.isEnabled = availability.transport
        commands.pauseCommand.isEnabled = availability.transport
        commands.togglePlayPauseCommand.isEnabled = availability.transport
        commands.skipForwardCommand.isEnabled = availability.skip
        commands.skipBackwardCommand.isEnabled = availability.skip
        commands.changePlaybackPositionCommand.isEnabled = availability.changePosition
        if availability.skipInterval > 0 {
            let intervals = [NSNumber(value: availability.skipInterval)]
            commands.skipForwardCommand.preferredIntervals = intervals
            commands.skipBackwardCommand.preferredIntervals = intervals
        }
    }

    package func publish(_ info: LuxNowPlayingInfo) {
        guard mayChangeTheSystem else { return }
        var values: [String: Any] = [
            MPNowPlayingInfoPropertyElapsedPlaybackTime: info.elapsed,
            MPNowPlayingInfoPropertyPlaybackRate: info.rate,
            MPNowPlayingInfoPropertyDefaultPlaybackRate: 1.0,
            MPNowPlayingInfoPropertyIsLiveStream: info.live
        ]
        if !info.metadata.title.isEmpty {
            values[MPMediaItemPropertyTitle] = info.metadata.title
        }
        if !info.metadata.artist.isEmpty {
            values[MPMediaItemPropertyArtist] = info.metadata.artist
        }
        if !info.metadata.albumTitle.isEmpty {
            values[MPMediaItemPropertyAlbumTitle] = info.metadata.albumTitle
        }
        if let duration = info.duration {
            values[MPMediaItemPropertyPlaybackDuration] = duration
        }
        if let image = info.metadata.artwork {
            values[MPMediaItemPropertyArtwork] = MPMediaItemArtwork(boundsSize: image.size) { @Sendable _ in image }
        }
        MPNowPlayingInfoCenter.default().nowPlayingInfo = values
    }

    package func clear() {
        guard mayChangeTheSystem else { return }
        MPNowPlayingInfoCenter.default().nowPlayingInfo = nil
    }

    private func register(
        _ command: MPRemoteCommand,
        _ handler: @escaping @MainActor @Sendable (LuxSystemCommand) -> LuxSystemCommandStatus,
        _ translate: @escaping @Sendable (MPRemoteCommandEvent) -> LuxSystemCommand?
    ) {
        let target = command.addTarget { @Sendable event in
            guard let request = translate(event) else { return .commandFailed }
            return Self.status(Self.onMain { handler(request) })
        }
        targets.append((command, target))
    }

    private nonisolated static func onMain(
        _ body: @MainActor @Sendable () -> LuxSystemCommandStatus
    ) -> LuxSystemCommandStatus {
        if Thread.isMainThread {
            return MainActor.assumeIsolated(body)
        }
        return DispatchQueue.main.sync {
            MainActor.assumeIsolated(body)
        }
    }

    private nonisolated static func status(_ status: LuxSystemCommandStatus) -> MPRemoteCommandHandlerStatus {
        switch status {
        case .success: .success
        case .noActionableItem: .noActionableNowPlayingItem
        case .commandFailed: .commandFailed
        }
    }
}
