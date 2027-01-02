import LuxConsumer
import QuartzCore
import XCTest

@testable import LuxPlayerUI

final class LuxUISpinnerAnimationTests: XCTestCase {
    @MainActor
    func testLoadingRotationUsesResolvedDelayAndKeyTimes() throws {
        let animation = try definition(property: "rotate", from: "0", to: "360")
        let layer = CALayer()
        animation.install(on: layer, at: 5, size: CGSize(width: 36, height: 36))
        let rotation = try XCTUnwrap(layer.animation(forKey: "transform.rotation.z") as? CAKeyframeAnimation)
        XCTAssertEqual(rotation.beginTime, 5.04, accuracy: 0.0001)
        XCTAssertEqual(rotation.duration, 1)
        XCTAssertEqual(rotation.repeatCount, .infinity)
        XCTAssertFalse(rotation.autoreverses)
        XCTAssertFalse(rotation.isRemovedOnCompletion)
        XCTAssertEqual(rotation.keyTimes, [0, 1])
        let values = try XCTUnwrap(rotation.values as? [Double])
        XCTAssertEqual(values.first, 0)
        XCTAssertEqual(try XCTUnwrap(values.last), 2 * .pi, accuracy: 0.0001)
    }

    @MainActor
    func testBufferingScaleAlternatesBothAxes() throws {
        let animation = try definition(property: "scale", from: "[1, 1]", to: "[0.5, 0.75]", alternate: true)
        let layer = CALayer()
        animation.install(on: layer, at: 5, size: CGSize(width: 36, height: 36))
        let horizontal = try XCTUnwrap(layer.animation(forKey: "transform.scale.x") as? CAKeyframeAnimation)
        let vertical = try XCTUnwrap(layer.animation(forKey: "transform.scale.y") as? CAKeyframeAnimation)
        XCTAssertTrue(horizontal.autoreverses)
        XCTAssertTrue(vertical.autoreverses)
        XCTAssertEqual(horizontal.values as? [Double], [1, 0.5])
        XCTAssertEqual(vertical.values as? [Double], [1, 0.75])
    }

    @MainActor
    func testResolvedSpringSamplesBecomeLinearKeyframes() throws {
        let animation = try definition(
            property: "translate", from: "[0, 0]", to: "[1, -1]",
            easing: #"{"kind":"samples","samples":[0,1.25,1]}"#)
        let layer = CALayer()
        animation.install(on: layer, at: 5, size: CGSize(width: 20, height: 30))
        let horizontal = try XCTUnwrap(layer.animation(forKey: "transform.translation.x") as? CAKeyframeAnimation)
        let vertical = try XCTUnwrap(layer.animation(forKey: "transform.translation.y") as? CAKeyframeAnimation)
        XCTAssertEqual(horizontal.keyTimes, [0, 0.5, 1])
        XCTAssertEqual(horizontal.values as? [Double], [0, 25, 20])
        XCTAssertEqual(vertical.values as? [Double], [0, -37.5, -30])
    }

    @MainActor
    func testReducedLoopPlaysOnlyAfterTheEnginePublishesTheMatchingVariant() throws {
        let full = try definition(property: "rotate", from: "0", to: "360")
        let reduced = try definition(property: "opacity", from: "1", to: "0.4")
        let loop = try playback()
        XCTAssertEqual(loop.spinnerDefinition(in: ["loading": full], reduceMotion: false), full)
        XCTAssertNil(loop.spinnerDefinition(in: ["loading": full], reduceMotion: true))

        let reducedLoop = try playback(reduced: true)
        XCTAssertEqual(reducedLoop.spinnerDefinition(in: ["loading": reduced], reduceMotion: true), reduced)
        XCTAssertNil(reducedLoop.spinnerDefinition(in: ["loading": reduced], reduceMotion: false))
    }

    @MainActor
    func testPressureAndStaticIconSuppressAnimationWithoutHidingTheSpinner() throws {
        let definition = try definition(property: "rotate", from: "0", to: "360")
        let pressure = try playback(giveWay: true)
        let staticIcon = try playback(staticIcon: true)
        for state in [pressure, staticIcon] {
            XCTAssertEqual(state.spinner?.slot, "loading")
            XCTAssertNil(state.spinnerDefinition(in: ["loading": definition], reduceMotion: false))
        }
    }

    @MainActor
    func testModelRetainsDefinitionsWhenOnlyThePlaybackSectionChanges() throws {
        let player = try LuxPlayer()
        let model = LuxUIModel(ui: try LuxUI(player: player))
        let frame = LuxUIFrame(changedSections: [.animation, .themeAnimations], nowMicroseconds: 0, versions: [])
        let definition = """
            {"animations":{"loading":{"loop":true,"alternate":false,"duration_ms":1000,"delay_ms":0,"tracks":[]}}}
            """
        model.apply(frame) { section in
            let json = section == .themeAnimations
                ? definition
                : #"{"give_way":false,"loops":[{"slot":"loading","static_icon":false,"reduced":false}]}"#
            return Data(json.utf8)
        }
        XCTAssertEqual(model.viewModel.animationDefinitions["loading"]?.durationMilliseconds, 1_000)
        XCTAssertFalse(try XCTUnwrap(model.viewModel.animationPlayback.spinner).staticIcon)

        let pressureFrame = LuxUIFrame(changedSections: [.animation], nowMicroseconds: 1, versions: [])
        model.apply(pressureFrame) { _ in
            Data(#"{"give_way":true,"loops":[{"slot":"loading","static_icon":true,"reduced":false}]}"#.utf8)
        }
        XCTAssertTrue(try XCTUnwrap(model.viewModel.animationPlayback.spinner).staticIcon)
        XCTAssertEqual(model.viewModel.animationDefinitions["loading"]?.durationMilliseconds, 1_000)
        XCTAssertNil(model.viewModel.animationPlayback.spinnerDefinition(
            in: model.viewModel.animationDefinitions, reduceMotion: false))
    }

    private func playback(
        giveWay: Bool = false, staticIcon: Bool = false, reduced: Bool = false
    ) throws -> LuxUIAnimationPlayback {
        let json = """
            {"give_way":\(giveWay),"loops":[{"slot":"loading","static_icon":\(staticIcon),"reduced":\(reduced)}]}
            """
        return try JSONDecoder().decode(LuxUIAnimationPlayback.self, from: Data(json.utf8))
    }

    private func definition(
        property: String, from: String, to: String, alternate: Bool = false,
        easing: String = #"{"kind":"linear"}"#
    ) throws -> LuxUISpinnerAnimation {
        let json = """
            {"animations":{"loading":{"loop":true,"alternate":\(alternate),"duration_ms":1000,"delay_ms":40,
             "tracks":[{"target":"icon","property":"\(property)","origin":[0.5,0.5],
                        "keyframes":[{"offset":0,"value":\(from),"easing":\(easing)},
                                     {"offset":1,"value":\(to),"easing":{"kind":"linear"}}]}]}}}
            """
        let definitions = try JSONDecoder().decode(LuxUIAnimationDefinitions.self, from: Data(json.utf8))
        return try XCTUnwrap(definitions.animations["loading"])
    }
}
