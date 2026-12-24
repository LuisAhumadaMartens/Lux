import CoreText
import UIKit

struct LuxCaptionColour: Equatable, Sendable {
    var red: Double
    var green: Double
    var blue: Double
    var alpha: Double

    static let clear = LuxCaptionColour(red: 0, green: 0, blue: 0, alpha: 0)

    init(red: Double, green: Double, blue: Double, alpha: Double) {
        self.red = red
        self.green = green
        self.blue = blue
        self.alpha = alpha
    }

    init?(hex: String) {
        let digits = hex.dropFirst()
        guard hex.hasPrefix("#"), digits.count == 6 || digits.count == 8,
            let value = UInt32(digits, radix: 16)
        else { return nil }
        let rgba = digits.count == 8 ? value : value << 8 | 0xFF
        self.init(
            red: Double(rgba >> 24 & 0xFF) / 255,
            green: Double(rgba >> 16 & 0xFF) / 255,
            blue: Double(rgba >> 8 & 0xFF) / 255,
            alpha: Double(rgba & 0xFF) / 255)
    }

    init(_ token: DesignTokens.Color) {
        self.init(red: token.srgb.red, green: token.srgb.green, blue: token.srgb.blue, alpha: token.alpha)
    }

    func withAlpha(_ alpha: Double) -> LuxCaptionColour {
        LuxCaptionColour(red: red, green: green, blue: blue, alpha: alpha)
    }

    var color: CGColor {
        UIColor(red: red, green: green, blue: blue, alpha: alpha).cgColor
    }

    static func resolve(
        preference: String?, opacity: Double?, author: LuxCaptionColour
    ) -> LuxCaptionColour {
        if let preference, let chosen = LuxCaptionColour(hex: preference) {
            return chosen.withAlpha(opacity ?? 1)
        }
        guard let opacity else { return author }
        return author.withAlpha(author.alpha * opacity)
    }
}

struct LuxCaptionStyle: Equatable {
    var fontSize: CGFloat
    var text: LuxCaptionColour
    var window: LuxCaptionColour
}

@MainActor
struct LuxCaptionText {
    private static let lineSpacing: CGFloat = 1.3
    private static let backgroundKey = NSAttributedString.Key("cat.lux.caption.background")

    let string: NSAttributedString
    let vertical: Bool
    let leftToRightColumns: Bool
    let boxColour: LuxCaptionColour
    let edge: String?
    let style: LuxCaptionStyle

    init(
        cue: LuxCaptionDocument.Cue,
        preferences: LuxCaptionDocument.Preferences,
        style: LuxCaptionStyle,
        frameHeight: CGFloat
    ) {
        self.style = style
        vertical = cue.isVertical
        leftToRightColumns = cue.writingMode == "vertical_lr"
        edge = preferences.edgeStyle
        if preferences.windowColor != nil || preferences.windowOpacity != nil {
            boxColour = .resolve(
                preference: preferences.windowColor, opacity: preferences.windowOpacity, author: .clear)
        } else {
            boxColour = .clear
        }
        let scale = CGFloat(preferences.fontSizeScale ?? 1)
        let basis = CGFloat(cue.fontSizeBasisHeight)
        let baseSize = style.fontSize * scale
        let result = NSMutableAttributedString()
        var lineSizes: [CGFloat] = [baseSize]
        for run in cue.runs {
            var size = baseSize
            if run.fontSize > 0 {
                size = basis > 0
                    ? frameHeight * CGFloat(run.fontSize) * scale / basis
                    : CGFloat(run.fontSize) * scale
            }
            let text = LuxCaptionColour.resolve(
                preference: preferences.textColor, opacity: preferences.textOpacity,
                author: run.colour.flatMap(LuxCaptionColour.init(hex:)) ?? style.text)
            let background = LuxCaptionColour.resolve(
                preference: preferences.backgroundColor, opacity: preferences.backgroundOpacity,
                author: run.background.flatMap(LuxCaptionColour.init(hex:)) ?? style.window)
            var attributes: [NSAttributedString.Key: Any] = [
                .font: Self.font(run: run, preference: preferences.fontFamily, size: max(1, size)),
                NSAttributedString.Key(kCTForegroundColorAttributeName as String): text.color,
                Self.backgroundKey: background.color,
            ]
            if run.underline {
                attributes[NSAttributedString.Key(kCTUnderlineStyleAttributeName as String)] =
                    CTUnderlineStyle.single.rawValue
            }
            for (index, part) in run.text.split(separator: "\n", omittingEmptySubsequences: false).enumerated() {
                if index > 0 {
                    result.append(NSAttributedString(string: "\n", attributes: attributes))
                    lineSizes.append(baseSize)
                }
                guard !part.isEmpty else { continue }
                result.append(NSAttributedString(string: String(part), attributes: attributes))
                lineSizes[lineSizes.count - 1] = max(lineSizes[lineSizes.count - 1], size)
            }
        }
        let ruby = cue.ruby.flatMap { $0.isEmpty ? nil : $0 }
        let pitch =
            basis > 0 && cue.lineHeight > 0 ? frameHeight * CGFloat(cue.lineHeight) * scale / basis : nil
        var location = 0
        let contents = result.string as NSString
        for size in lineSizes {
            guard location < contents.length else { break }
            let range = contents.paragraphRange(for: NSRange(location: location, length: 0))
            let height = pitch ?? size * Self.lineSpacing
            result.addAttribute(
                NSAttributedString.Key(kCTParagraphStyleAttributeName as String),
                value: Self.paragraphStyle(
                    cue: cue, minimumHeight: height, maximumHeight: ruby == nil ? height : 0),
                range: range)
            location = NSMaxRange(range)
        }
        if let ruby, result.length > 0 {
            let annotation = CTRubyAnnotationCreateWithAttributes(
                .auto, .auto, .before, ruby as CFString,
                [kCTRubyAnnotationSizeFactorAttributeName: 0.5] as CFDictionary)
            result.addAttribute(
                NSAttributedString.Key(kCTRubyAnnotationAttributeName as String), value: annotation,
                range: NSRange(location: 0, length: result.length))
        }
        if vertical {
            Self.standUpright(result)
        }
        string = result
    }

    private static func isUpright(_ scalar: Unicode.Scalar) -> Bool {
        switch scalar.value {
        case 0x1100...0x11FF, 0x2E80...0x9FFF, 0xA960...0xA97F, 0xAC00...0xD7FF, 0xF900...0xFAFF,
            0xFE10...0xFE6F, 0xFF00...0xFF60, 0xFFE0...0xFFE6, 0x1F300...0x1FAFF, 0x20000...0x3FFFD:
            true
        default:
            false
        }
    }

    private static func standUpright(_ text: NSMutableAttributedString) {
        var location = 0
        for scalar in text.string.unicodeScalars {
            let length = scalar.utf16.count
            if isUpright(scalar) {
                text.addAttribute(
                    NSAttributedString.Key(kCTVerticalFormsAttributeName as String), value: true,
                    range: NSRange(location: location, length: length))
            }
            location += length
        }
    }

    private static func paragraphStyle(
        cue: LuxCaptionDocument.Cue, minimumHeight: CGFloat, maximumHeight: CGFloat
    ) -> CTParagraphStyle {
        var alignment: CTTextAlignment =
            switch cue.textAlign {
            case "left": .left
            case "right": .right
            default: .center
            }
        var direction: CTWritingDirection = cue.direction == "rtl" ? .rightToLeft : .leftToRight
        var minimum = minimumHeight
        var maximum = maximumHeight
        return withUnsafeBytes(of: &alignment) { alignment in
            withUnsafeBytes(of: &direction) { direction in
                withUnsafeBytes(of: &minimum) { minimum in
                    withUnsafeBytes(of: &maximum) { maximum in
                        let settings = [
                            CTParagraphStyleSetting(
                                spec: .alignment, valueSize: alignment.count, value: alignment.baseAddress!),
                            CTParagraphStyleSetting(
                                spec: .baseWritingDirection, valueSize: direction.count,
                                value: direction.baseAddress!),
                            CTParagraphStyleSetting(
                                spec: .minimumLineHeight, valueSize: minimum.count, value: minimum.baseAddress!),
                            CTParagraphStyleSetting(
                                spec: .maximumLineHeight, valueSize: maximum.count, value: maximum.baseAddress!),
                        ]
                        return CTParagraphStyleCreate(settings, settings.count)
                    }
                }
            }
        }
    }

    private static func familyName(_ name: String) -> String? {
        switch name {
        case "monospace_serif", "monospaceSerif": "Courier New"
        case "proportional_serif", "proportionalSerif", "serif": "Georgia"
        case "monospace_sans", "monospaceSansSerif", "monospace": "Menlo"
        case "proportional_sans", "proportionalSansSerif", "sansSerif", "sans-serif": "Helvetica Neue"
        case "casual": "Chalkboard SE"
        case "cursive": "Snell Roundhand"
        case "default", "small_caps": nil
        default: name
        }
    }

    static func font(
        run: LuxCaptionDocument.Run, preference: String?, size: CGFloat
    ) -> UIFont {
        var descriptor = UIFont.systemFont(ofSize: size).fontDescriptor
        if let family = (preference ?? run.fontFamily).flatMap(familyName),
            UIFont.familyNames.contains(family)
        {
            descriptor = UIFontDescriptor(fontAttributes: [.family: family])
        }
        if preference == "small_caps" {
            descriptor = descriptor.addingAttributes([
                .featureSettings: [
                    [
                        UIFontDescriptor.FeatureKey.type: kLowerCaseType,
                        UIFontDescriptor.FeatureKey.selector: kLowerCaseSmallCapsSelector,
                    ]
                ]
            ])
        }
        var traits: UIFontDescriptor.SymbolicTraits = []
        if run.bold {
            traits.insert(.traitBold)
        }
        if run.italic {
            traits.insert(.traitItalic)
        }
        if !traits.isEmpty, let styled = descriptor.withSymbolicTraits(traits) {
            descriptor = styled
        }
        return UIFont(descriptor: descriptor, size: size)
    }

    private var frameAttributes: CFDictionary? {
        guard vertical else { return nil }
        let progression: CTFrameProgression = leftToRightColumns ? .leftToRight : .rightToLeft
        return [kCTFrameProgressionAttributeName: progression.rawValue] as CFDictionary
    }

    func size(fitting maximum: CGSize) -> CGSize {
        guard string.length > 0 else { return .zero }
        let framesetter = CTFramesetterCreateWithAttributedString(string)
        let constraint =
            vertical ? CGSize(width: maximum.height, height: .greatestFiniteMagnitude) : maximum
        let suggested = CTFramesetterSuggestFrameSizeWithConstraints(
            framesetter, CFRange(location: 0, length: 0), nil, constraint, nil)
        let along = ceil(suggested.width) + 1
        let across = ceil(suggested.height) + 1
        return vertical ? CGSize(width: across, height: along) : CGSize(width: along, height: across)
    }

    func draw(in context: CGContext, rect: CGRect) {
        if boxColour.alpha > 0 {
            context.setFillColor(boxColour.color)
            context.fill(rect)
        }
        guard string.length > 0 else { return }
        context.saveGState()
        defer { context.restoreGState() }
        context.textMatrix = .identity
        context.translateBy(x: rect.minX, y: rect.maxY)
        context.scaleBy(x: 1, y: -1)
        let framesetter = CTFramesetterCreateWithAttributedString(string)
        let frame = CTFramesetterCreateFrame(
            framesetter, CFRange(location: 0, length: 0),
            CGPath(rect: CGRect(origin: .zero, size: rect.size), transform: nil), frameAttributes)
        drawBackgrounds(of: frame, in: context)
        let shadows: [(CGSize, CGFloat, LuxCaptionColour)] =
            switch edge {
            case "raised":
                [(CGSize(width: 1, height: 1), 0, style.window), (CGSize(width: -1, height: -1), 0, style.text)]
            case "depressed":
                [(CGSize(width: -1, height: -1), 0, style.window), (CGSize(width: 1, height: 1), 0, style.text)]
            case "uniform":
                Array(repeating: (CGSize.zero, 3, style.window.withAlpha(1)), count: 3)
            case "drop_shadow":
                [(CGSize(width: 2, height: 2), 3, style.window.withAlpha(1))]
            default:
                []
            }
        let scale = context.ctm.a == 0 ? 1 : abs(context.ctm.a)
        for (offset, blur, colour) in shadows {
            context.saveGState()
            context.setShadow(
                offset: CGSize(width: offset.width * scale, height: offset.height * scale),
                blur: blur * scale, color: colour.color)
            CTFrameDraw(frame, context)
            context.restoreGState()
        }
        CTFrameDraw(frame, context)
    }

    private func drawBackgrounds(of frame: CTFrame, in context: CGContext) {
        guard let lines = CTFrameGetLines(frame) as? [CTLine] else { return }
        var origins = [CGPoint](repeating: .zero, count: lines.count)
        CTFrameGetLineOrigins(frame, CFRange(location: 0, length: 0), &origins)
        for (line, origin) in zip(lines, origins) {
            guard let runs = CTLineGetGlyphRuns(line) as? [CTRun] else { continue }
            for run in runs {
                let attributes = CTRunGetAttributes(run) as NSDictionary
                guard let value = attributes[Self.backgroundKey.rawValue] else { continue }
                let colour = value as! CGColor
                guard colour.alpha > 0 else { continue }
                var ascent: CGFloat = 0
                var descent: CGFloat = 0
                let advance = CGFloat(
                    CTRunGetTypographicBounds(run, CFRange(location: 0, length: 0), &ascent, &descent, nil))
                var position = CGPoint.zero
                CTRunGetPositions(run, CFRange(location: 0, length: 1), &position)
                let background: CGRect
                if vertical {
                    background = CGRect(
                        x: origin.x - descent, y: origin.y - position.x - advance,
                        width: ascent + descent, height: advance)
                } else {
                    background = CGRect(
                        x: origin.x + position.x, y: origin.y - descent,
                        width: advance, height: ascent + descent)
                }
                context.setFillColor(colour)
                context.fill(background)
            }
        }
    }
}
