package cat.lux.compose

import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEvent
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.isShiftPressed
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.nativeKeyCode
import androidx.compose.ui.input.key.type

internal fun luxKeyName(
    key: Key,
    shift: Boolean,
): String? =
    when (key) {
        Key.DirectionUp -> "ArrowUp"
        Key.DirectionDown -> "ArrowDown"
        Key.DirectionLeft -> "ArrowLeft"
        Key.DirectionRight -> "ArrowRight"
        Key.DirectionCenter, Key.Enter, Key.NumPadEnter -> "Enter"
        Key.Spacebar -> "Space"
        Key.K -> "k"
        Key.J, Key.MediaRewind -> "j"
        Key.L, Key.MediaFastForward -> "l"
        Key.M -> "m"
        Key.F -> "f"
        Key.C -> "c"
        Key.Escape -> "Escape"
        Key.Tab -> if (shift) "Shift+Tab" else "Tab"
        Key.MediaPlayPause -> "MediaPlayPause"
        Key.MediaPlay -> "MediaPlay"
        Key.MediaPause -> "MediaPause"
        else -> null
    }

private val REPEATABLE_NAMES = setOf("ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight", "j", "l")

internal class LuxKeyHandler {
    private val held = mutableSetOf<Int>()

    fun handle(
        event: KeyEvent,
        dispatch: (String) -> Boolean,
    ): Boolean {
        val code = event.key.nativeKeyCode
        if (event.type == KeyEventType.KeyUp) {
            return held.remove(code)
        }
        if (event.type != KeyEventType.KeyDown) {
            return false
        }
        val name = luxKeyName(event.key, event.isShiftPressed) ?: return false
        if (event.nativeKeyEvent.repeatCount > 0 && name !in REPEATABLE_NAMES) {
            return code in held
        }
        val handled = dispatch(name)
        if (handled) {
            held.add(code)
        }
        return handled
    }
}
