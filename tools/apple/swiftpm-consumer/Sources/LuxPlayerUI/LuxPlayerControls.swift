import LuxConsumer
import SwiftUI

public struct LuxPlayerControls: View {
    private let model: LuxUIModel
    private let icons: LuxUIIcons?
    private let overrides: DesignTokens.Overrides
    private let density: DesignTokens.Density

    @Environment(\.colorScheme) private var colorScheme
    @Environment(\.colorSchemeContrast) private var contrast
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    public init(
        model: LuxUIModel,
        icons: LuxUIIcons? = nil,
        density: DesignTokens.Density = .phone,
        overrides: DesignTokens.Overrides = DesignTokens.Overrides()
    ) {
        self.model = model
        self.icons = icons
        self.density = density
        self.overrides = overrides
    }

    private var theme: LuxUITheme {
        LuxUITheme(
            context: LuxUITheme.context(
                colorScheme: colorScheme, contrast: contrast, reduceMotion: reduceMotion, density: density),
            overrides: overrides)
    }

    public var body: some View {
        let theme = theme
        let modes = model.viewModel.modes
        ZStack {
            if modes.spinner {
                ProgressView()
                    .progressViewStyle(.circular)
                    .tint(theme.onScrim.tokens.lux_token_color_stext_sprimary.luxColor)
                    .accessibilityIdentifier("lux.spinner")
            }
            if let error = modes.error {
                LuxUIErrorPanel(error: error, model: model, theme: theme)
            }
            if modes.chromeVisible {
                VStack(spacing: 0) {
                    Spacer(minLength: 0)
                    LuxUIControlBar(model: model, icons: icons, theme: theme.onScrim)
                }
            }
            if model.viewModel.menu.open {
                LuxUIMenuView(model: model, theme: theme)
            }
        }
        .environment(\.layoutDirection, modes.rtl ? .rightToLeft : .leftToRight)
        .onChange(of: model.viewModel.announcements.queue.last?.sequence) {
            announceLatest()
        }
    }

    private func announceLatest() {
        guard let latest = model.viewModel.announcements.queue.last else { return }
        let text = model.messages.string(for: latest.key, args: latest.args)
        var announcement = AttributedString(text)
        announcement.accessibilitySpeechAnnouncementPriority = latest.politeness == "assertive" ? .high : .default
        AccessibilityNotification.Announcement(announcement).post()
    }
}

struct LuxUIControlBar: View {
    let model: LuxUIModel
    let icons: LuxUIIcons?
    let theme: LuxUITheme

    var body: some View {
        let controls = model.viewModel.controls.items.filter(\.visible)
        let progress = controls.filter { $0.slot == "progress" }
        let leading = controls.filter { $0.slot == "leading" }
        let trailing = controls.filter { $0.slot == "trailing" }
        let tokens = theme.tokens
        VStack(spacing: tokens.lux_token_spacing_ssmall) {
            ForEach(progress) { control in
                LuxUIControlView(control: control, model: model, icons: icons, theme: theme)
            }
            HStack(spacing: tokens.lux_token_spacing_smedium) {
                ForEach(leading) { control in
                    LuxUIControlView(control: control, model: model, icons: icons, theme: theme)
                }
                Spacer(minLength: 0)
                ForEach(trailing) { control in
                    LuxUIControlView(control: control, model: model, icons: icons, theme: theme)
                }
            }
        }
        .padding(tokens.lux_token_spacing_smedium)
        .background(tokens.lux_token_color_ssurface_sscrim.luxColor)
        .accessibilityElement(children: .contain)
        .accessibilityIdentifier("lux.controls")
    }
}

struct LuxUIControlView: View {
    let control: LuxUIControl
    let model: LuxUIModel
    let icons: LuxUIIcons?
    let theme: LuxUITheme

    @ScaledMetric private var minimumTarget: CGFloat = 44

    var body: some View {
        let tokens = theme.tokens
        let label = model.messages.string(for: control.labelKey)
        if control.role == "slider" {
            LuxUISlider(control: control, model: model, theme: theme, label: label)
        } else {
            Button {
                model.send(control.kind == "custom" ? .activateCustom(controlID: Int32(control.controlID))
                                                     : .activate(controlID: Int32(control.controlID)))
            } label: {
                icon(label: label)
                    .frame(minWidth: max(minimumTarget, tokens.lux_token_target_sminimum), minHeight: max(minimumTarget, tokens.lux_token_target_sminimum))
                    .foregroundStyle(
                        (control.enabled
                            ? tokens.lux_token_color_stext_sprimary
                            : tokens.lux_token_color_stext_sdisabled).luxColor)
            }
            .buttonStyle(.plain)
            .disabled(!control.enabled)
            .accessibilityLabel(label)
            .accessibilityAddTraits(control.pressed == true ? [.isButton, .isSelected] : .isButton)
            .accessibilityIdentifier("lux.control.\(control.name)")
        }
    }

    @ViewBuilder
    private func icon(label: String) -> some View {
        if let image = icons?.image(for: control.iconToken) {
            image.renderingMode(.template).resizable().scaledToFit()
                .frame(width: minimumTarget * 0.6, height: minimumTarget * 0.6)
        } else {
            Text(label).font(.body)
        }
    }
}

struct LuxUISlider: View {
    let control: LuxUIControl
    let model: LuxUIModel
    let theme: LuxUITheme
    let label: String

    @State private var scrubbing = false

    private var isSeekBar: Bool { control.name == "seek_bar" }

    var body: some View {
        let tokens = theme.tokens
        let seek = model.viewModel.seekBar
        let fraction = isSeekBar ? seek.fraction : normalised
        GeometryReader { proxy in
            ZStack(alignment: .leading) {
                Capsule().fill(tokens.lux_token_color_stext_sdisabled.luxColor)
                Capsule().fill(tokens.lux_token_color_saccent_splayed.luxColor)
                    .frame(width: max(0, proxy.size.width * fraction))
            }
            .contentShape(Rectangle())
            .modifier(
                LuxUIScrubGesture(
                    width: proxy.size.width,
                    onChange: { drag(to: $0) },
                    onEnd: { finishDrag() }))
        }
        .frame(height: max(tokens.lux_token_spacing_smedium, 8))
        .padding(.vertical, tokens.lux_token_spacing_ssmall)
        .disabled(!control.enabled)
        .accessibilityElement()
        .accessibilityLabel(label)
        .accessibilityValue(accessibilityValue)
        .accessibilityAdjustableAction { direction in
            switch direction {
            case .increment: step(1)
            case .decrement: step(-1)
            @unknown default: break
            }
        }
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
        let tokens = theme.tokens
        VStack(spacing: tokens.lux_token_spacing_ssmall) {
            Text(model.messages.string(for: "error.title")).font(.headline)
            Text(model.messages.string(for: "error.message", args: ["code": .integer(Int64(error.code)), "category": .string("other")]))
                .font(.body)
        }
        .padding(tokens.lux_token_spacing_slarge)
        .foregroundStyle(tokens.lux_token_color_stext_sprimary.luxColor)
        .background(
            tokens.lux_token_color_ssurface_selevated.luxColor,
            in: RoundedRectangle(cornerRadius: tokens.lux_token_radius_smedium))
        .accessibilityElement(children: .combine)
        .accessibilityIdentifier("lux.error")
    }
}

struct LuxUIMenuView: View {
    let model: LuxUIModel
    let theme: LuxUITheme

    var body: some View {
        let tokens = theme.tokens
        let menu = model.viewModel.menu
        let level = menu.currentLevel
        VStack(alignment: .leading, spacing: 0) {
            if !menu.path.isEmpty {
                Button(model.messages.string(for: "control.settings")) { model.send(.menuBack) }
                    .accessibilityIdentifier("lux.menu.back")
            }
            ForEach(Array((level?.children ?? []).enumerated()), id: \.element.id) { index, node in
                Button {
                    model.send(.menuPick(index: Int32(index)))
                } label: {
                    HStack {
                        Text(model.messages.string(for: node.labelKey, args: node.labelArgs))
                        Spacer(minLength: 0)
                        if node.selected {
                            Image(systemName: "checkmark").accessibilityHidden(true)
                        }
                    }
                    .padding(tokens.lux_token_spacing_smedium)
                }
                .buttonStyle(.plain)
                .accessibilityAddTraits(node.selected ? .isSelected : [])
                .accessibilityIdentifier("lux.menu.item.\(node.id)")
            }
        }
        .foregroundStyle(tokens.lux_token_color_stext_sprimary.luxColor)
        .background(
            tokens.lux_token_color_ssurface_selevated.luxColor,
            in: RoundedRectangle(cornerRadius: tokens.lux_token_radius_smedium))
        .padding(tokens.lux_token_spacing_smedium)
        .accessibilityElement(children: .contain)
        .accessibilityIdentifier("lux.menu")
    }
}

struct LuxUIScrubGesture: ViewModifier {
    let width: CGFloat
    let onChange: (Double) -> Void
    let onEnd: () -> Void

    func body(content: Content) -> some View {
        #if os(tvOS)
        content
        #else
        content.gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { value in
                    onChange(max(0, min(1, value.location.x / max(width, 1))))
                }
                .onEnded { _ in
                    onEnd()
                })
        #endif
    }
}
