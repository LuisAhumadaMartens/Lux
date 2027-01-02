import LuxConsumer
import SwiftUI
#if os(iOS) || os(tvOS)
import UIKit
#endif

public struct LuxPlayerControls: View {
    private let model: LuxUIModel
    private let icons: LuxUIIcons?
    private let overrides: DesignTokens.Overrides
    private let density: DesignTokens.Density
    private let font: String?
    private let title: String?

    @State private var ownedRemote: LuxRemoteController

    @Environment(\.colorScheme) private var colorScheme
    @Environment(\.colorSchemeContrast) private var contrast
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    public init(
        model: LuxUIModel,
        icons: LuxUIIcons? = nil,
        density: DesignTokens.Density = .platformDefault,
        overrides: DesignTokens.Overrides = DesignTokens.Overrides(),
        remote: LuxRemoteController? = nil,
        font: String? = nil,
        title: String? = nil
    ) {
        self.model = model
        _ownedRemote = State(initialValue: remote ?? LuxRemoteController(target: model))
        self.icons = icons
        self.density = density
        self.overrides = overrides
        self.font = font
        self.title = title
    }

    private var theme: LuxUITheme {
        let resolved = model.viewModel.theme
        return LuxUITheme(
            context: LuxUITheme.context(
                colorScheme: colorScheme, contrast: contrast, reduceMotion: reduceMotion, density: density),
            overrides: overrides,
            resolved: resolved.tokens.isEmpty ? nil : resolved,
            inheritedFont: font)
    }

    public var body: some View {
        LuxPlayerControlsBody(model: model, icons: icons, theme: theme, remote: ownedRemote, title: title)
    }
}

struct LuxPlayerControlsBody: View {
    let model: LuxUIModel
    let icons: LuxUIIcons?
    let theme: LuxUITheme
    let remote: LuxRemoteController
    var title: String?
    var postAnnouncement: (AttributedString) -> Void = { AccessibilityNotification.Announcement($0).post() }

    @FocusState private var focused: String?
    @Environment(\.luxDisplayGamut) private var displayGamut

    var body: some View {
        let modes = model.viewModel.modes
        ZStack {
            if !modes.pip.suspended {
                controls
            }
        }
        .onChange(of: theme.context, initial: true) {
            reportDisplay()
        }
        .onChange(of: ObjectIdentifier(model)) {
            reportDisplay()
        }
        .onChange(of: displayGamut) {
            reportDisplay()
        }
        .onChange(of: model.viewModel.announcements.queue.last?.sequence) {
            announceLatest()
        }
        .onChange(of: model.viewModel.focus.target) {
            if focused != model.viewModel.focus.target {
                focused = model.viewModel.focus.target
            }
        }
        .onChange(of: focused) {
            mirrorFocus()
        }
        .onChange(of: modes.chromeVisible) {
            if modes.chromeVisible {
                if let target = model.viewModel.focus.target {
                    focused = target
                } else {
                    model.send(.focusChrome)
                }
            }
        }
    }

    private var controls: some View {
        let modes = model.viewModel.modes
        return ZStack {
            if !modes.ad.active {
                LuxUITouchSurface(model: model)
            }
            if !modes.chromeVisible, !modes.ad.active, !model.viewModel.menu.open, modes.error == nil {
                LuxUIRemoteSurface(remote: remote)
            }
            if modes.chromeVisible, theme.resolved != nil, model.viewModel.layout.active {
                LuxUIThemedControls(
                    model: model, icons: icons, theme: theme, remote: remote, focus: $focused, title: title)
            } else if modes.chromeVisible {
                VStack(spacing: 0) {
                    Spacer(minLength: 0)
                    LuxUIControlBar(model: model, icons: icons, theme: theme.onScrim, remote: remote, focus: $focused)
                        .luxCaptionObstacle()
                        .modifier(LuxUIControlBarHeight(model: model))
                }
            }
            if let replay = model.viewModel.controls.items.first(where: { $0.isCentreReplay && $0.visible }) {
                LuxUIControlView(control: replay, model: model, icons: icons, theme: theme, remote: remote, focus: $focused)
                    .luxCaptionObstacle()
            }
            if modes.spinner {
                spinner(theme: theme)
                    .luxCaptionObstacle()
                    .accessibilityIdentifier("lux.spinner")
                    .allowsHitTesting(false)
            }
            if let error = modes.error {
                LuxUIErrorPanel(error: error, model: model, theme: theme)
                    .luxCaptionObstacle()
            }
            if model.viewModel.menu.open {
                LuxUIMenuView(model: model, theme: theme)
            }
        }
        .environment(\.layoutDirection, modes.rtl ? .rightToLeft : .leftToRight)
        .modifier(LuxUIRemoteCommands(remote: remote))
    }

    private func reportDisplay() {
        model.reportDisplay(contexts: theme.context.uiContexts, gamut: displayGamut == .P3 ? .displayP3 : .srgb)
    }

    @ViewBuilder
    private func spinner(theme: LuxUITheme) -> some View {
        let playback = model.viewModel.animationPlayback
        if let loop = playback.spinner, let resolved = theme.resolved, let drawing = resolved.icons["spinner"] {
            LuxUIAnimatedSpinner(
                drawing: LuxUIThemeDrawingView(
                    drawing: drawing, currentColor: theme.mediaForeground.cgColor ?? CGColor(gray: 1, alpha: 1),
                    tokens: resolved),
                animation: playback.spinnerDefinition(
                    in: model.viewModel.animationDefinitions, reduceMotion: theme.context.motion == .reduced),
                side: theme.targetMinimum)
            .frame(width: theme.targetMinimum, height: theme.targetMinimum)
            .id(loop.slot)
        } else {
            ProgressView()
                .progressViewStyle(.circular)
                .tint(theme.mediaForeground)
        }
    }

    private func mirrorFocus() {
        guard let name = focused, name != model.viewModel.focus.target,
              let control = model.viewModel.control(named: name), control.isFocusTarget
        else { return }
        model.send(.focus(controlID: Int32(control.controlID)))
    }

    private func announceLatest() {
        guard let latest = model.viewModel.announcements.queue.last else { return }
        let text = model.messages.string(for: latest.key, args: latest.args)
        var announcement = AttributedString(text)
        announcement.accessibilitySpeechAnnouncementPriority = latest.politeness == "assertive" ? .high : .default
        postAnnouncement(announcement)
    }
}

struct LuxUIControlBar: View {
    let model: LuxUIModel
    let icons: LuxUIIcons?
    let theme: LuxUITheme
    let remote: LuxRemoteController
    let focus: FocusState<String?>.Binding

    var body: some View {
        let controls = model.viewModel.controls.items.filter { $0.visible && !$0.isCentreReplay }
        let progress = controls.filter { $0.slot == "progress" }
        let leading = controls.filter { $0.slot == "leading" }
        let trailing = controls.filter { $0.slot == "trailing" }
        VStack(spacing: theme.spacingSmall) {
            ForEach(progress) { control in
                LuxUIControlView(control: control, model: model, icons: icons, theme: theme, remote: remote, focus: focus)
            }
            ViewThatFits(in: .horizontal) {
                HStack(spacing: theme.spacingMedium) {
                    controlViews(leading)
                    Spacer(minLength: 0)
                    controlViews(trailing)
                }
                LazyVGrid(
                    columns: Array(repeating: GridItem(.flexible(), spacing: theme.spacingMedium), count: 2),
                    spacing: theme.spacingMedium
                ) {
                    controlViews(leading + trailing)
                }
            }
        }
        .padding(theme.spacingMedium)
        .background(theme.scrim)
        .modifier(LuxUIFocusSection())
        .accessibilityElement(children: .contain)
        .accessibilityIdentifier("lux.controls")
        .environment(\.layoutDirection, model.viewModel.modes.controlBarRightToLeft ? .rightToLeft : .leftToRight)
    }

    private func controlViews(_ controls: [LuxUIControl]) -> some View {
        ForEach(controls) { control in
            LuxUIControlView(control: control, model: model, icons: icons, theme: theme, remote: remote, focus: focus)
        }
    }
}

struct LuxUIControlBarHeight: ViewModifier {
    let model: LuxUIModel

    @State private var measured: CGFloat = 0

    func body(content: Content) -> some View {
        content
            .onGeometryChange(for: CGFloat.self) { proxy in
                proxy.size.height
            } action: { height in
                measured = height
                model.controlBarHeight = height
            }
            .onAppear {
                if measured > 0 {
                    model.controlBarHeight = measured
                }
            }
            .onDisappear {
                model.controlBarHeight = 0
            }
    }
}

struct LuxUIControlView: View {
    let control: LuxUIControl
    let model: LuxUIModel
    let icons: LuxUIIcons?
    let theme: LuxUITheme
    let remote: LuxRemoteController
    let focus: FocusState<String?>.Binding

    @ScaledMetric private var minimumTarget: CGFloat = 44

    var body: some View {
        let label = model.messages.string(for: control.labelKey)
        if control.role == "slider" {
            LuxUISlider(control: control, model: model, theme: theme, label: label, remote: remote, focus: focus)
        } else {
            Button {
                model.send(control.kind == "custom" ? .activateCustom(controlID: Int32(control.controlID))
                                                     : .activate(controlID: Int32(control.controlID)))
            } label: {
                icon(label: label)
                    .frame(
                        minWidth: max(minimumTarget, theme.targetMinimum),
                        minHeight: max(minimumTarget, theme.targetMinimum))
                    .foregroundStyle(foreground)
                    .background(
                        theme.buttonBackground(
                            enabled: control.enabled, pressed: control.pressed == true, focused: isFocused),
                        in: RoundedRectangle(cornerRadius: theme.buttonRadius))
                    .opacity(control.enabled ? 1 : theme.disabledOpacity)
            }
            .modifier(LuxUIControlButtonStyle(theme: theme))
            .disabled(!control.enabled)
            .modifier(LuxUIFocusBinding(focus: focus, name: control.isFocusTarget ? control.name : nil))
            .accessibilityLabel(label)
            .accessibilityAddTraits(control.pressed == true ? [.isButton, .isSelected] : .isButton)
            .accessibilityIdentifier("lux.control.\(control.name)")
        }
    }

    private var isFocused: Bool {
        LuxUIPlatform.isTelevision && focus.wrappedValue == control.name
    }

    private var foreground: Color {
        theme.buttonForeground(enabled: control.enabled, pressed: control.pressed == true, focused: isFocused)
    }

    private var themeIcon: LuxUIThemeDrawing? {
        guard control.iconToken.hasPrefix("icon.") else { return nil }
        return theme.resolved?.icons[String(control.iconToken.dropFirst("icon.".count))]
    }

    @ViewBuilder
    private func icon(label: String) -> some View {
        if let drawing = themeIcon {
            LuxUIThemeDrawingView(
                drawing: drawing, currentColor: foreground.cgColor ?? CGColor(gray: 1, alpha: 1),
                tokens: theme.resolved ?? LuxUIResolvedTheme(), overrides: theme.overrides)
                .frame(width: minimumTarget * 0.6, height: minimumTarget * 0.6)
        } else if let image = icons?.image(for: control.iconToken) {
            image.renderingMode(.template).resizable().scaledToFit()
                .environment(\.layoutDirection, .leftToRight)
                .frame(width: minimumTarget * 0.6, height: minimumTarget * 0.6)
        } else {
            Text(label).luxFont(theme)
        }
    }
}

struct LuxUISlider: View {
    let control: LuxUIControl
    let model: LuxUIModel
    let theme: LuxUITheme
    let label: String
    let remote: LuxRemoteController
    let focus: FocusState<String?>.Binding

    @State private var scrubbing = false
    @State private var adjustingVolume = false

    private var isSeekBar: Bool { control.name == "seek_bar" }

    var body: some View {
        let seek = model.viewModel.seekBar
        let fraction = isSeekBar ? seek.fraction : normalised
        let rightToLeft = model.viewModel.modes.controlBarRightToLeft
        let target = max(44, theme.targetMinimum)
        GeometryReader { proxy in
            ZStack(alignment: rightToLeft ? .trailing : .leading) {
                Capsule().fill(theme.seekTrack)
                Capsule().fill(theme.seekPlayed)
                    .frame(width: max(0, proxy.size.width * fraction))
                if adjustingVolume {
                    let diameter = max(theme.spacingMedium, 8)
                    Circle()
                        .fill(theme.focusRing)
                        .frame(width: diameter, height: diameter)
                        .offset(x: (rightToLeft ? -1 : 1) * max(0, proxy.size.width - diameter) * fraction)
                        .accessibilityHidden(true)
                }
            }
            .frame(height: max(theme.spacingMedium, 8))
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .contentShape(Rectangle())
            .modifier(
                LuxUIScrubGesture(
                    width: proxy.size.width, rightToLeft: rightToLeft,
                    onChange: { drag(to: $0) },
                    onEnd: { finishDrag() }))
        }
        .environment(\.layoutDirection, .leftToRight)
        .frame(minWidth: target)
        .frame(height: target)
        .disabled(!control.enabled)
        .accessibilityElement()
        .accessibilityLabel(label)
        .accessibilityValue(accessibilityValue)
        .accessibilityAddTraits(adjustingVolume ? .isSelected : [])
        .accessibilityAdjustableAction { direction in
            switch direction {
            case .increment: step(1)
            case .decrement: step(-1)
            @unknown default: break
            }
        }
        .modifier(
            LuxUISliderRemote(
                remote: remote, model: model, focusable: control.isFocusTarget, seeks: control.takesRemoteSeek,
                focused: focus.wrappedValue == control.name,
                adjustingVolume: $adjustingVolume,
                volumeStep: control.name == "volume" ? { forward in
                    step(forward != rightToLeft ? 1 : -1)
                } : nil))
        .modifier(LuxUIFocusBinding(focus: focus, name: control.isFocusTarget ? control.name : nil))
        .modifier(
            LuxUIFocusIndicator(
                isFocused: LuxUIPlatform.isTelevision && focus.wrappedValue == control.name, theme: theme))
        .accessibilityIdentifier("lux.control.\(control.name)")
    }

    private var normalised: Double {
        guard let minimum = control.valueMin, let maximum = control.valueMax, let now = control.valueNow,
              maximum > minimum else { return 0 }
        return max(0, min(1, (now - minimum) / (maximum - minimum)))
    }

    private var accessibilityValue: String {
        if let text = control.valueText {
            return model.messages.string(for: text)
        }
        return "\(Int((isSeekBar ? model.viewModel.seekBar.fraction : normalised) * 100))%"
    }

    private func drag(to position: Double) {
        if isSeekBar {
            model.send(scrubbing ? .scrubMove(fraction: position) : .scrubBegin(fraction: position))
            scrubbing = true
        } else {
            model.send(.setVolume(position))
        }
    }

    private func finishDrag() {
        if isSeekBar, scrubbing {
            model.send(.scrubEnd)
        }
        scrubbing = false
    }

    private func step(_ steps: Int32) {
        model.send(isSeekBar ? .seek(steps: steps) : .volume(steps: steps))
    }
}

struct LuxUIErrorPanel: View {
    let error: LuxUIError
    let model: LuxUIModel
    let theme: LuxUITheme

    var body: some View {
        VStack(spacing: theme.spacingSmall) {
            Text(model.messages.string(for: "error.title")).luxFont(theme, title: true)
            Text(model.messages.string(for: "error.message", args: ["code": .integer(Int64(error.code)), "category": .string("other")]))
                .luxFont(theme)
        }
        .padding(theme.spacingLarge)
        .foregroundStyle(theme.textPrimary)
        .background(theme.elevated, in: RoundedRectangle(cornerRadius: theme.radiusMedium))
        .accessibilityElement(children: .combine)
        .accessibilityIdentifier("lux.error")
    }
}

struct LuxUIMenuView: View {
    let model: LuxUIModel
    let theme: LuxUITheme

    var body: some View {
        let menu = model.viewModel.menu
        VStack(alignment: .leading, spacing: 0) {
            if !menu.path.isEmpty {
                Button(model.messages.string(for: "control.settings")) { model.send(.menuBack) }
                    .modifier(LuxUIMenuBackStyle(theme: theme))
                    .accessibilityIdentifier("lux.menu.back")
            }
            ViewThatFits(in: .vertical) {
                choices(menu).fixedSize(horizontal: false, vertical: true)
                ScrollView {
                    choices(menu)
                }
            }
            .id(menu.path)
        }
        .luxFont(theme)
        .foregroundStyle(theme.textPrimary)
        .background(theme.elevated, in: RoundedRectangle(cornerRadius: theme.radiusMedium))
        .luxCaptionObstacle()
        .padding(theme.spacingMedium)
        .accessibilityElement(children: .contain)
        .accessibilityIdentifier("lux.menu")
    }

    private func choices(_ menu: LuxUIMenu) -> some View {
        VStack(alignment: .leading, spacing: 0) {
            ForEach(Array((menu.currentLevel?.children ?? []).enumerated()), id: \.element.id) { index, node in
                Button {
                    model.send(.menuPick(index: Int32(index)))
                } label: {
                    HStack {
                        Text(model.messages.string(for: node.labelKey, args: node.labelArgs))
                            .fixedSize(horizontal: false, vertical: true)
                        Spacer(minLength: 0)
                        if node.selected {
                            Image(systemName: "checkmark").accessibilityHidden(true)
                        }
                    }
                    .padding(theme.spacingMedium)
                    .contentShape(Rectangle())
                }
                .modifier(LuxUIMenuRowStyle(theme: theme))
                .accessibilityAddTraits(node.selected ? .isSelected : [])
                .accessibilityIdentifier("lux.menu.item.\(node.id)")
            }
        }
    }
}

struct LuxUIScrubGesture: ViewModifier {
    let width: CGFloat
    let rightToLeft: Bool
    let onChange: (Double) -> Void
    let onEnd: () -> Void

    func body(content: Content) -> some View {
        #if os(tvOS)
        content
        #else
        content.gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { value in
                    let fraction = max(0, min(1, value.location.x / max(width, 1)))
                    onChange(rightToLeft ? 1 - fraction : fraction)
                }
                .onEnded { _ in
                    onEnd()
                })
        #endif
    }
}

extension LuxUIControl {
    public var isFocusTarget: Bool { visible && enabled && focusable }

    fileprivate var isCentreReplay: Bool { name == "replay_centre" }
    var takesRemoteSeek: Bool { name == "seek_bar" }
}

extension LuxUIDirection {
    #if os(tvOS)
    init(_ direction: MoveCommandDirection) {
        switch direction {
        case .up: self = .up
        case .down: self = .down
        case .left: self = .left
        case .right: self = .right
        @unknown default: self = .down
        }
    }
    #endif
}

struct LuxUIFocusSection: ViewModifier {
    func body(content: Content) -> some View {
        #if os(tvOS)
        content.focusSection()
        #else
        content
        #endif
    }
}

struct LuxUIRemoteCommands: ViewModifier {
    let remote: LuxRemoteController

    func body(content: Content) -> some View {
        #if os(tvOS)
        content
            .onPlayPauseCommand { remote.handle(.playPause) }
            .onExitCommand { remote.handle(.exit) }
        #else
        content
        #endif
    }
}

struct LuxUISliderRemote: ViewModifier {
    let remote: LuxRemoteController
    let model: LuxUIModel
    let focusable: Bool
    let seeks: Bool
    let focused: Bool
    @Binding var adjustingVolume: Bool
    let volumeStep: ((Bool) -> Void)?

    func body(content: Content) -> some View {
        #if os(tvOS)
        content
            .focusable(focusable)
            .onMoveCommand(perform: moveCommand)
            .onTapGesture {
                if volumeStep != nil, focused, focusable {
                    adjustingVolume.toggle()
                    model.send(.showControls)
                } else {
                    remote.handle(.select)
                }
            }
            .onExitCommand(perform: exitAdjustmentCommand)
            .onChange(of: focused && focusable) { _, canAdjust in
                if !canAdjust {
                    adjustingVolume = false
                }
            }
            .background {
                if seeks {
                    LuxUISeekHold(remote: remote, focused: focused)
                        .accessibilityHidden(true)
                }
            }
        #else
        content
        #endif
    }

    #if os(tvOS)
    private var exitAdjustmentCommand: (() -> Void)? {
        guard adjustingVolume, focused, focusable else { return nil }
        return {
            adjustingVolume = false
            model.send(.showControls)
        }
    }

    private var moveCommand: ((MoveCommandDirection) -> Void)? {
        if adjustingVolume, focused, focusable, let volumeStep {
            return { direction in
                if direction == .left || direction == .right {
                    volumeStep(direction == .right)
                }
            }
        }
        guard seeks else { return nil }
        return { direction in
            if direction == .left || direction == .right {
                remote.handle(.move(LuxUIDirection(direction)))
            }
        }
    }
    #endif
}

struct LuxUITouchSurface: View {
    let model: LuxUIModel
    #if os(iOS)
    @State private var previousTap: LuxUISurfaceTap?
    #endif

    var body: some View {
        #if os(tvOS)
        EmptyView()
        #elseif os(iOS)
        GeometryReader { geometry in
            surface
                .gesture(SpatialTapGesture().onEnded { tap in
                    handleTap(at: tap.location, width: geometry.size.width)
                })
                .accessibilityHidden(true)
        }
        .ignoresSafeArea()
        #else
        surface
            .onTapGesture { model.send(.toggleControls) }
            .accessibilityHidden(true)
            .ignoresSafeArea()
        #endif
    }

    private var surface: some View {
        Color.clear
            .contentShape(Rectangle())
    }

    #if os(iOS)
    private func handleTap(at point: CGPoint, width: CGFloat) {
        let previous = previousTap
        previousTap = nil
        if width > 0, let device,
           let intent = model.doubleTapSeekIntent(fraction: Double(point.x / width), device: device) {
            let tap = LuxUISurfaceTap(point: point, width: width, time: .now)
            if let previous, tap.matches(previous) {
                model.send(intent)
                return
            }
            previousTap = tap
        }
        model.send(.toggleControls)
    }

    private var device: LuxUITouchDevice? {
        switch UIDevice.current.userInterfaceIdiom {
        case .phone: .phone
        case .pad: .tablet
        default: nil
        }
    }
    #endif
}

#if os(iOS)
struct LuxUISurfaceTap {
    let point: CGPoint
    let width: CGFloat
    let time: ContinuousClock.Instant

    func matches(_ previous: Self) -> Bool {
        width == previous.width
            && (point.x < width / 2) == (previous.point.x < previous.width / 2)
            && previous.time.duration(to: time) <= .milliseconds(300)
            && hypot(point.x - previous.point.x, point.y - previous.point.y) <= 48
    }
}
#endif

struct LuxUIRemoteSurface: View {
    let remote: LuxRemoteController

    var body: some View {
        #if os(tvOS)
        Button { remote.handle(.select) } label: { Color.clear }
            .buttonStyle(.plain)
            .onMoveCommand { remote.handle(.move(LuxUIDirection($0))) }
            .accessibilityIdentifier("lux.remote.surface")
        #else
        EmptyView()
        #endif
    }
}

struct LuxUIFocusBinding: ViewModifier {
    let focus: FocusState<String?>.Binding
    let name: String?

    func body(content: Content) -> some View {
        if let name {
            content.focused(focus, equals: name)
        } else {
            content
        }
    }
}
