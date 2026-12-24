import LuxConsumer
import SwiftUI
import UIKit

public struct LuxVideoView: UIViewRepresentable {
    private let player: LuxPlayer
    private let captionBottomInset: CGFloat
    private let captionOverrides: DesignTokens.Overrides

    public init(
        player: LuxPlayer,
        captionBottomInset: CGFloat = 0,
        captionOverrides: DesignTokens.Overrides = DesignTokens.Overrides()
    ) {
        self.player = player
        self.captionBottomInset = captionBottomInset
        self.captionOverrides = captionOverrides
    }

    public func makeUIView(context: Context) -> LuxVideoUIView {
        let view = LuxVideoUIView(player: player)
        update(view)
        return view
    }

    public func updateUIView(_ view: LuxVideoUIView, context: Context) {
        view.player = player
        update(view)
    }

    private func update(_ view: LuxVideoUIView) {
        view.captionBottomInset = captionBottomInset
        view.captionOverrides = captionOverrides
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
            captions?.invalidate()
            captions = nil
            attach()
        }
    }

    public var captionBottomInset: CGFloat = 0 {
        didSet { captions?.bottomInset = captionBottomInset }
    }

    public var captionOverrides = DesignTokens.Overrides() {
        didSet { captions?.overrides = captionOverrides }
    }

    private(set) var captions: LuxCaptionDriver?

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
        captions?.windowChanged()
    }

    private func attach() {
        guard let player else {
            failure = nil
            return
        }
        if captions == nil {
            let driver = LuxCaptionDriver(player: player, host: self)
            driver.bottomInset = captionBottomInset
            driver.overrides = captionOverrides
            captions = driver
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
