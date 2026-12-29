#if os(tvOS)
import SwiftUI
import UIKit

struct LuxUISeekHold: UIViewRepresentable {
    let remote: LuxRemoteController
    let focused: Bool

    func makeUIView(context: Context) -> LuxUISeekHoldView {
        LuxUISeekHoldView(remote: remote)
    }

    func updateUIView(_ view: LuxUISeekHoldView, context: Context) {
        view.seekBarHasFocus = focused
    }

    static func dismantleUIView(_ view: LuxUISeekHoldView, coordinator: ()) {
        view.detach()
    }
}

final class LuxUISeekHoldView: UIView, UIGestureRecognizerDelegate {
    var seekBarHasFocus = false {
        didSet {
            if !seekBarHasFocus {
                remote.endSeekHold()
            }
        }
    }

    private let remote: LuxRemoteController
    private var holds: [(recognizer: UILongPressGestureRecognizer, direction: LuxUIDirection)] = []

    init(remote: LuxRemoteController) {
        self.remote = remote
        super.init(frame: .zero)
        isUserInteractionEnabled = false
        let arrows: [(UIPress.PressType, LuxUIDirection)] = [(.leftArrow, .left), (.rightArrow, .right)]
        holds = arrows.map { press, direction in
            let recognizer = UILongPressGestureRecognizer(target: self, action: #selector(holdChanged))
            recognizer.allowedPressTypes = [NSNumber(value: press.rawValue)]
            recognizer.allowedTouchTypes = []
            recognizer.minimumPressDuration = 0.4
            recognizer.delegate = self
            return (recognizer, direction)
        }
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError()
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        detach()
        for hold in holds {
            window?.addGestureRecognizer(hold.recognizer)
        }
    }

    func detach() {
        remote.endSeekHold()
        for hold in holds {
            hold.recognizer.view?.removeGestureRecognizer(hold.recognizer)
        }
    }

    override func gestureRecognizerShouldBegin(_ recognizer: UIGestureRecognizer) -> Bool {
        seekBarHasFocus
    }

    func gestureRecognizer(_ recognizer: UIGestureRecognizer, shouldReceive press: UIPress) -> Bool {
        seekBarHasFocus
    }

    func gestureRecognizer(
        _ recognizer: UIGestureRecognizer, shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer
    ) -> Bool {
        true
    }

    @objc private func holdChanged(_ recognizer: UILongPressGestureRecognizer) {
        switch recognizer.state {
        case .began:
            if seekBarHasFocus, let hold = holds.first(where: { $0.recognizer === recognizer }) {
                remote.beginSeekHold(hold.direction)
            }
        case .ended, .cancelled, .failed:
            remote.endSeekHold()
        default:
            break
        }
    }
}
#endif
