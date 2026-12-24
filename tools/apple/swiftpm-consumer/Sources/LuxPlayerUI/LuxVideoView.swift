import AVFoundation
import LuxConsumer
import SwiftUI
import UIKit

public struct LuxVideoView: UIViewRepresentable {
    private let player: LuxPlayer
    private let captionBottomInset: CGFloat
    private let captionOverrides: DesignTokens.Overrides
    private let presentation: LuxVideoPresentation

    public init(
        player: LuxPlayer,
        captionBottomInset: CGFloat = 0,
        captionOverrides: DesignTokens.Overrides = DesignTokens.Overrides(),
        presentation: LuxVideoPresentation = LuxVideoPresentation()
    ) {
        self.presentation = presentation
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
        view.presentation = presentation
    }

    public static func dismantleUIView(_ view: LuxVideoUIView, coordinator: ()) {
        view.player = nil
    }
}

public final class LuxVideoUIView: UIView {
    public var player: LuxPlayer? {
        didSet {
            guard player !== oldValue else { return }
            if let observer {
                oldValue?.removeDrainObserver(observer)
                self.observer = nil
            }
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

    public var presentation = LuxVideoPresentation() {
        didSet {
            guard presentation != oldValue else { return }
            applyPresentation()
        }
    }

    private(set) var captions: LuxCaptionDriver?
    private var observer: UUID?

    public private(set) var failure: LuxError?

    public init(player: LuxPlayer? = nil) {
        super.init(frame: .zero)
        backgroundColor = .black
        clipsToBounds = true
        isUserInteractionEnabled = false
        self.player = player
        attach()
    }

    isolated deinit {
        if let observer {
            player?.removeDrainObserver(observer)
        }
    }

    public override func layoutSubviews() {
        super.layoutSubviews()
        applyVideoGravity()
    }

    private func applyPresentation() {
        backgroundColor = UIColor(cgColor: presentation.fill.cgColor)
        applyVideoGravity()
    }

    private func applyVideoGravity() {
        let gravity = presentation.fit.videoGravity
        for sublayer in layer.sublayers ?? [] {
            if let display = sublayer as? AVSampleBufferDisplayLayer, display.videoGravity != gravity {
                display.videoGravity = gravity
            } else if let playerLayer = sublayer as? AVPlayerLayer, playerLayer.videoGravity != gravity {
                playerLayer.videoGravity = gravity
            }
        }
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
        if observer == nil {
            observer = player.addDrainObserver { [weak self] in
                self?.applyVideoGravity()
            }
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
