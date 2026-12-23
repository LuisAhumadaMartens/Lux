import LuxConsumer
import SwiftUI
import UIKit

public struct LuxVideoView: UIViewRepresentable {
    private let player: LuxPlayer

    public init(player: LuxPlayer) {
        self.player = player
    }

    public func makeUIView(context: Context) -> LuxVideoUIView {
        LuxVideoUIView(player: player)
    }

    public func updateUIView(_ view: LuxVideoUIView, context: Context) {
        view.player = player
    }

    public static func dismantleUIView(_ view: LuxVideoUIView, coordinator: ()) {
        view.player = nil
    }
}

public final class LuxVideoUIView: UIView {
    public var player: LuxPlayer? {
        didSet {
            guard player !== oldValue else { return }
            oldValue?.detachVideoOutput(layer)
            attach()
        }
    }

    public private(set) var failure: LuxError?

    public init(player: LuxPlayer? = nil) {
        super.init(frame: .zero)
        backgroundColor = .black
        isUserInteractionEnabled = false
        self.player = player
        attach()
    }

    @available(*, unavailable)
    public required init?(coder: NSCoder) {
        return nil
    }

    public override func didMoveToWindow() {
        super.didMoveToWindow()
        if window != nil {
            attach()
        }
    }

    private func attach() {
        guard let player else {
            failure = nil
            return
        }
        do {
            try player.setVideoOutput(layer)
            failure = nil
        } catch let error as LuxError {
            failure = error
        } catch {
            failure = .unknown(-1)
        }
    }
}
