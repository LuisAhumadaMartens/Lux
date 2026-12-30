package cat.lux.compose

import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.MotionDurationScale
import cat.lux.LuxUiIntent
import cat.lux.LuxUiMotion
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiAnnouncements
import cat.lux.core.LuxUiControls
import cat.lux.core.LuxUiFocus
import cat.lux.core.LuxUiMenu
import cat.lux.core.LuxUiModes
import cat.lux.core.LuxUiSeekBar
import cat.lux.core.LuxUiThemeLayout
import cat.lux.core.renderer.LuxRendererContext
import cat.lux.settings.LuxSettings

public class LuxChromeState @JvmOverloads constructor(
    public val controls: State<LuxUiControls>,
    public val menu: State<LuxUiMenu>,
    public val seekBar: State<LuxUiSeekBar>,
    public val focus: State<LuxUiFocus>,
    public val announcements: State<LuxUiAnnouncements>,
    public val modes: State<LuxUiModes>,
    public val nowUs: () -> Long,
    public val send: (intent: LuxUiIntent, argument: Int, value: Double) -> Unit,
    public val dispatchKey: (key: String) -> Boolean,
    public val themeLayout: State<LuxUiThemeLayout> = mutableStateOf(luxInactiveLayout()),
) {
    internal var seekTapPolicy: () -> LuxSeekTapPolicy = { LuxSeekTapPolicy() }
}

@Composable
@OptIn(LuxRendererContext::class)
public fun rememberLuxChromeState(ui: LuxUi): LuxChromeState =
    key(ui) {
        val motion = if (prefersReducedMotion()) LuxUiMotion.Reduced else LuxUiMotion.Full
        val renderer = remember { Any() }
        DisposableEffect(ui, renderer) {
            onDispose { ui.reportRendererMotion(renderer, null) }
        }
        SideEffect { ui.reportRendererMotion(renderer, motion) }
        val controls = ui.controls.collectAsState()
        val menu = ui.menu.collectAsState()
        val seekBar = ui.seekBar.collectAsState()
        val focus = ui.focus.collectAsState()
        val announcements = ui.announcements.collectAsState()
        val modes = ui.modes.collectAsState()
        val themeLayout = ui.themeLayout.collectAsState()
        remember {
            LuxChromeState(
                controls = controls,
                menu = menu,
                seekBar = seekBar,
                focus = focus,
                announcements = announcements,
                modes = modes,
                nowUs = { ui.nowUs() },
                send = { intent, argument, value ->
                    if (!ui.isClosed) {
                        ui.send(intent, argument, value)
                    }
                },
                dispatchKey = { name -> !ui.isClosed && ui.dispatchKey(name) },
                themeLayout = themeLayout,
            ).also { state -> state.seekTapPolicy = { readSeekTapPolicy(ui) } }
        }
    }

@Composable
internal fun prefersReducedMotion(): Boolean {
    val scale = rememberCoroutineScope().coroutineContext[MotionDurationScale]
    return scale?.scaleFactor == 0f
}

private fun readSeekTapPolicy(ui: LuxUi): LuxSeekTapPolicy =
    if (ui.isClosed) {
        LuxSeekTapPolicy(enabled = false)
    } else {
        LuxSeekTapPolicy(
            enabled = ui.getSetting(LuxSettings.UI_DOUBLE_TAP_SEEK_ENABLED),
            devices = ui.getSetting(LuxSettings.UI_DOUBLE_TAP_SEEK_DEVICES),
        )
    }
