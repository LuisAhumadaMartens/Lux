package cat.lux.compose

import androidx.compose.runtime.MutableState
import androidx.compose.runtime.mutableStateOf
import cat.lux.LuxUiIntent
import cat.lux.LuxUiLayout
import cat.lux.LuxUiPresentation
import cat.lux.LuxUiSlot
import cat.lux.core.LuxUiAd
import cat.lux.core.LuxUiAdOwner
import cat.lux.core.LuxUiAdState
import cat.lux.core.LuxUiAnnouncements
import cat.lux.core.LuxUiControl
import cat.lux.core.LuxUiControlKind
import cat.lux.core.LuxUiControls
import cat.lux.core.LuxUiError
import cat.lux.core.LuxUiFocus
import cat.lux.core.LuxUiMenu
import cat.lux.core.LuxUiModes
import cat.lux.core.LuxUiPhase
import cat.lux.core.LuxUiPictureInPicture
import cat.lux.core.LuxUiPlayhead
import cat.lux.core.LuxUiRange
import cat.lux.core.LuxUiRole
import cat.lux.core.LuxUiSeekBar
import cat.lux.core.LuxUiSkip
import cat.lux.core.LuxUiSpan
import cat.lux.core.LuxUiText
import cat.lux.core.LuxUiThemeLayout
import cat.lux.core.LuxUiVideoFit

internal data class Sent(val intent: LuxUiIntent, val argument: Int, val value: Double)

internal const val DURATION_US = 600_000_000L

internal fun control(
    id: Int,
    name: String,
    slot: LuxUiSlot,
    labelKey: String,
    iconToken: String,
    kind: LuxUiControlKind = LuxUiControlKind.Button,
    visible: Boolean = true,
    pressed: Boolean? = null,
    range: LuxUiRange? = null,
    valueText: LuxUiText? = null,
): LuxUiControl =
    LuxUiControl(
        controlId = id,
        name = name,
        kind = kind,
        role = if (kind == LuxUiControlKind.Slider) LuxUiRole.Slider else LuxUiRole.Button,
        slot = slot,
        visible = visible,
        enabled = true,
        focusable = true,
        pressed = pressed,
        expanded = null,
        labelKey = labelKey,
        iconToken = iconToken,
        range = range,
        valueText = valueText,
    )

internal fun seekControl(now: Double = 0.0): LuxUiControl =
    control(
        id = 2,
        name = "seek_bar",
        slot = LuxUiSlot.Progress,
        labelKey = "control.seek",
        iconToken = "icon.seek",
        kind = LuxUiControlKind.Slider,
        range = LuxUiRange(0.0, 1.0, now),
        valueText = LuxUiText("value.time_of_total", mapOf("elapsed_s" to 1.0, "total_s" to 600.0)),
    )

internal fun defaultControls(): List<LuxUiControl> =
    listOf(
        seekControl(),
        control(1, "play_pause", LuxUiSlot.Leading, "control.play", "icon.play"),
        control(
            3,
            "mute",
            LuxUiSlot.Leading,
            "control.mute",
            "icon.volume_on",
            LuxUiControlKind.ToggleButton,
            pressed = false,
        ),
        control(6, "settings", LuxUiSlot.Trailing, "control.settings", "icon.settings", LuxUiControlKind.MenuButton),
        control(
            7,
            "fullscreen",
            LuxUiSlot.Trailing,
            "control.fullscreen",
            "icon.fullscreen_enter",
            LuxUiControlKind.ToggleButton,
            pressed = false,
        ),
    )

internal fun seekBar(positionUs: Long): LuxUiSeekBar =
    LuxUiSeekBar(
        version = 1,
        playhead = LuxUiPlayhead(positionUs, 0.0, 0),
        durationUs = DURATION_US,
        durationKnown = true,
        live = false,
        atLiveEdge = false,
        window = LuxUiSpan(0, DURATION_US),
        buffered = listOf(LuxUiSpan(0, DURATION_US / 2)),
        adMarkers = emptyList(),
        scrub = null,
    )

internal fun ad(active: Boolean): LuxUiAd =
    LuxUiAd(
        active = active,
        owner = LuxUiAdOwner.Ui,
        skip = LuxUiSkip.Waiting,
        phase = LuxUiAdState.Playing,
        providerOwnsSkip = false,
        showCountdown = true,
        showPodPosition = true,
        countdownSeconds = 5,
        podIndex = 1,
        podSize = 2,
    )

internal fun modes(
    layout: LuxUiLayout = LuxUiLayout.Mobile,
    chromeVisible: Boolean = true,
    adActive: Boolean = false,
    error: LuxUiError? = null,
): LuxUiModes =
    LuxUiModes(
        version = 1,
        phase = LuxUiPhase.Paused,
        spinner = false,
        error = error,
        chromeVisible = chromeVisible,
        ad = ad(adActive),
        presentation = LuxUiPresentation.Inline,
        pictureInPicture =
            LuxUiPictureInPicture(
                suspended = false,
                held = false,
                restore = LuxUiPresentation.Inline,
                captionsMirrored = false,
            ),
        layout = layout,
        rightToLeft = false,
        controlBarRightToLeft = false,
        videoFit = LuxUiVideoFit.Contain,
    )

internal class LuxChromeFixture(initialModes: LuxUiModes = modes()) {
    val controls: MutableState<LuxUiControls> = mutableStateOf(LuxUiControls(1, defaultControls()))
    val menu: MutableState<LuxUiMenu> = mutableStateOf(LuxUiMenu(1, false, emptyList(), 0, null))
    val seekBar: MutableState<LuxUiSeekBar> = mutableStateOf(seekBar(1_000_000))
    val modes: MutableState<LuxUiModes> = mutableStateOf(initialModes)
    val announcements = mutableStateOf(LuxUiAnnouncements(1, emptyList()))
    val focus: MutableState<LuxUiFocus> = mutableStateOf(LuxUiFocus(1, "play_pause", "play_pause", emptyList()))
    val themeLayout: MutableState<LuxUiThemeLayout> = mutableStateOf(luxInactiveLayout())
    val sent = mutableListOf<Sent>()
    val keys = mutableListOf<String>()

    val state =
        LuxChromeState(
            controls = controls,
            menu = menu,
            seekBar = seekBar,
            focus = focus,
            announcements = announcements,
            modes = modes,
            nowUs = { 0 },
            send = { intent, argument, value -> sent.add(Sent(intent, argument, value)) },
            dispatchKey = { name -> keys.add(name) },
            themeLayout = themeLayout,
        )
}
