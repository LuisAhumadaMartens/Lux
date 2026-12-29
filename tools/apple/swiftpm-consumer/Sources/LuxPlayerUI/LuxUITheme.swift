import SwiftUI
import UIKit

public struct LuxUITheme: Sendable {
    public let context: DesignTokens.Context
    public let tokens: DesignTokens.Tokens
    private let overrides: DesignTokens.Overrides

    public init(context: DesignTokens.Context, overrides: DesignTokens.Overrides = DesignTokens.Overrides()) {
        self.context = context
        self.overrides = overrides
        self.tokens = DesignTokens.Tokens(context: context, overrides: overrides)
    }

    public var onScrim: LuxUITheme {
        var context = context
        context.scheme = .dark
        return LuxUITheme(context: context, overrides: overrides)
    }

    public static func context(
        colorScheme: ColorScheme,
        contrast: ColorSchemeContrast,
        reduceMotion: Bool,
        density: DesignTokens.Density
    ) -> DesignTokens.Context {
        DesignTokens.Context(
            scheme: colorScheme == .dark ? .dark : .light,
            contrast: contrast == .increased ? .high : .normal,
            density: density,
            motion: reduceMotion ? .reduced : .full,
            dynamicRange: .sdr)
    }
}

extension DesignTokens.Density {
    @MainActor @usableFromInline
    static var platformDefault: Self {
        switch UIDevice.current.userInterfaceIdiom {
        case .tv: .tv
        case .pad: .tablet
        default: .phone
        }
    }
}

extension DesignTokens.Context {
    var uiContexts: LuxUIContexts {
        let uiDensity: LuxUIContexts.Density = switch density {
        case .desktop: .desktop
        case .phone: .phone
        case .tablet: .tablet
        case .tv: .tv
        }
        return LuxUIContexts(
            scheme: scheme == .dark ? .dark : .light,
            highContrast: contrast == .high,
            density: uiDensity,
            reducedMotion: motion == .reduced,
            highDynamicRange: dynamicRange == .hdr)
    }
}

extension DesignTokens.Color {
    var luxColor: Color { swiftUIColor }
}
