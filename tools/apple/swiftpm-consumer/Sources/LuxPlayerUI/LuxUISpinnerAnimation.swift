import QuartzCore
import SwiftUI

struct LuxUIAnimationPlayback: Decodable, Equatable, Sendable {
    struct Loop: Decodable, Equatable, Sendable {
        let slot: String
        let staticIcon: Bool
        let reduced: Bool

        private enum CodingKeys: String, CodingKey {
            case slot, reduced
            case staticIcon = "static_icon"
        }
    }

    var giveWay = false
    var loops: [Loop] = []

    private enum CodingKeys: String, CodingKey {
        case giveWay = "give_way"
        case loops
    }

    var spinner: Loop? {
        loops.first { $0.slot == "loading" || $0.slot == "buffering" }
    }

    func spinnerDefinition(
        in definitions: [String: LuxUISpinnerAnimation], reduceMotion: Bool
    ) -> LuxUISpinnerAnimation? {
        guard let spinner, !giveWay, !spinner.staticIcon, spinner.reduced == reduceMotion,
              let definition = definitions[spinner.slot], definition.loop else { return nil }
        return definition
    }
}

struct LuxUIAnimationDefinitions: Decodable {
    let animations: [String: LuxUISpinnerAnimation]
}

struct LuxUISpinnerAnimation: Decodable, Equatable, Sendable {
    struct Easing: Decodable, Equatable, Sendable {
        let kind: String
        let curve: [Float]?
        let samples: [Double]?

        var timingFunction: CAMediaTimingFunction {
            if kind == "curve", let curve, curve.count == 4 {
                return CAMediaTimingFunction(controlPoints: curve[0], curve[1], curve[2], curve[3])
            }
            return CAMediaTimingFunction(name: .linear)
        }
    }

    struct Keyframe: Decodable, Equatable, Sendable {
        let offset: Double
        let values: [Double]
        let easing: Easing

        private enum CodingKeys: String, CodingKey {
            case offset, value, easing
        }

        init(from decoder: any Decoder) throws {
            let container = try decoder.container(keyedBy: CodingKeys.self)
            offset = try container.decode(Double.self, forKey: .offset)
            easing = try container.decode(Easing.self, forKey: .easing)
            if let scalar = try? container.decode(Double.self, forKey: .value) {
                values = [scalar]
            } else {
                values = (try? container.decode([Double].self, forKey: .value)) ?? []
            }
        }
    }

    struct Track: Decodable, Equatable, Sendable {
        let target: String
        let property: String
        let origin: [Double]
        let keyframes: [Keyframe]

        func components(size: CGSize) -> [(String, Double)] {
            guard target == "icon" else { return [] }
            switch property {
            case "opacity": return [("opacity", 1)]
            case "translate": return [("transform.translation.x", size.width), ("transform.translation.y", size.height)]
            case "scale" where origin == [0.5, 0.5]: return [("transform.scale.x", 1), ("transform.scale.y", 1)]
            case "rotate" where origin == [0.5, 0.5]: return [("transform.rotation.z", .pi / 180)]
            default: return []
            }
        }

        func keyframeAnimation(component: Int, path: String, multiplier: Double) -> CAKeyframeAnimation? {
            guard keyframes.count >= 2, keyframes.allSatisfy({ $0.values.indices.contains(component) }),
                  let first = keyframes.first, let last = keyframes.last,
                  first.offset == 0, last.offset == 1 else { return nil }
            var values = [NSNumber(value: first.values[component] * multiplier)]
            var times = [NSNumber(value: first.offset)]
            var functions: [CAMediaTimingFunction] = []
            for (start, end) in zip(keyframes, keyframes.dropFirst()) {
                let initial = start.values[component]
                let final = end.values[component]
                if start.easing.kind == "samples", let samples = start.easing.samples, samples.count >= 2 {
                    for index in 1..<(samples.count - 1) {
                        let fraction = Double(index) / Double(samples.count - 1)
                        times.append(NSNumber(value: start.offset + (end.offset - start.offset) * fraction))
                        values.append(NSNumber(value: (initial + (final - initial) * samples[index]) * multiplier))
                        functions.append(CAMediaTimingFunction(name: .linear))
                    }
                }
                times.append(NSNumber(value: end.offset))
                values.append(NSNumber(value: final * multiplier))
                functions.append(start.easing.timingFunction)
            }
            let animation = CAKeyframeAnimation(keyPath: path)
            animation.values = values
            animation.keyTimes = times
            animation.timingFunctions = functions
            return animation
        }
    }

    let loop: Bool
    let alternate: Bool
    let durationMilliseconds: Double
    let delayMilliseconds: Double
    let tracks: [Track]

    private enum CodingKeys: String, CodingKey {
        case loop, alternate, tracks
        case durationMilliseconds = "duration_ms"
        case delayMilliseconds = "delay_ms"
    }

    func install(on layer: CALayer, at time: CFTimeInterval, size: CGSize) {
        guard loop, durationMilliseconds > 0 else { return }
        for track in tracks {
            for (index, component) in track.components(size: size).enumerated() {
                let (path, multiplier) = component
                guard let animation = track.keyframeAnimation(component: index, path: path, multiplier: multiplier)
                else { continue }
                animation.duration = durationMilliseconds / 1_000
                animation.beginTime = time + delayMilliseconds / 1_000
                animation.repeatCount = .infinity
                animation.autoreverses = alternate
                animation.isRemovedOnCompletion = false
                layer.add(animation, forKey: path)
            }
        }
    }
}

struct LuxUIAnimatedSpinner: UIViewControllerRepresentable {
    let drawing: LuxUIThemeDrawingView
    let animation: LuxUISpinnerAnimation?
    let side: CGFloat

    func makeUIViewController(context: Context) -> UIHostingController<LuxUIThemeDrawingView> {
        let controller = UIHostingController(rootView: drawing)
        controller.view.backgroundColor = .clear
        controller.view.isUserInteractionEnabled = false
        return controller
    }

    func updateUIViewController(_ controller: UIHostingController<LuxUIThemeDrawingView>, context: Context) {
        controller.rootView = drawing
        guard animation != context.coordinator.animation || side != context.coordinator.side else { return }
        context.coordinator.animation = animation
        context.coordinator.side = side
        let layer = controller.view.layer
        layer.removeAllAnimations()
        animation?.install(
            on: layer, at: layer.convertTime(CACurrentMediaTime(), from: nil),
            size: CGSize(width: side, height: side))
    }

    func makeCoordinator() -> Coordinator {
        Coordinator()
    }

    final class Coordinator {
        var animation: LuxUISpinnerAnimation?
        var side: CGFloat?
    }
}
