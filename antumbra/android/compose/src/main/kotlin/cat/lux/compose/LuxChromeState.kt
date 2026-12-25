package cat.lux.compose

import androidx.compose.runtime.Composable
import androidx.compose.runtime.State
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import cat.lux.LuxUiIntent
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiAnnouncements
import cat.lux.core.LuxUiControls
import cat.lux.core.LuxUiFocus
import cat.lux.core.LuxUiMenu
import cat.lux.core.LuxUiModes
import cat.lux.core.LuxUiSeekBar
import cat.lux.core.LuxUiThemeTokens

public class LuxChromeState(
    public val controls: State<LuxUiControls>,
    public val menu: State<LuxUiMenu>,
    public val seekBar: State<LuxUiSeekBar>,
    public val focus: State<LuxUiFocus>,
    public val announcements: State<LuxUiAnnouncements>,
    public val modes: State<LuxUiModes>,
    public val nowUs: () -> Long,
    public val send: (intent: LuxUiIntent, argument: Int, value: Double) -> Unit,
    public val dispatchKey: (key: String) -> Boolean,
    public val themeTokens: State<LuxUiThemeTokens?> = mutableStateOf(null),
)

@Composable
public fun rememberLuxChromeState(ui: LuxUi): LuxChromeState =
    key(ui) {
        val controls = ui.controls.collectAsState()
        val menu = ui.menu.collectAsState()
        val seekBar = ui.seekBar.collectAsState()
        val focus = ui.focus.collectAsState()
        val announcements = ui.announcements.collectAsState()
        val modes = ui.modes.collectAsState()
        val themeTokens = ui.themeTokens.collectAsState()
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
                themeTokens = themeTokens,
            )
        }
    }
