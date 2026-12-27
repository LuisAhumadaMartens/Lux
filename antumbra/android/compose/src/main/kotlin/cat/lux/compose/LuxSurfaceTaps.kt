package cat.lux.compose

import android.content.pm.PackageManager
import android.content.res.Configuration
import android.view.ViewConfiguration
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.runtime.Composable
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalViewConfiguration
import cat.lux.LuxUiIntent
import cat.lux.LuxUiLayout

private const val TABLET_SMALLEST_WIDTH_DP = 600
private const val TOUCH = "touch"

internal enum class LuxDeviceClass(val settingValue: String) {
    Phone("phone"),
    Tablet("tablet"),
    Desktop("desktop"),
    Television("tv"),
}

internal data class LuxSeekTapPolicy(
    val enabled: Boolean = true,
    val devices: List<String> = listOf(TOUCH),
) {
    fun seeks(
        device: LuxDeviceClass,
        touch: Boolean,
    ): Boolean = enabled && (device.settingValue in devices || (touch && TOUCH in devices))
}

private data class LuxSurfaceTap(
    val steps: Int,
    val touch: Boolean,
    val position: Offset,
    val width: Int,
    val timeMillis: Long,
) {
    fun completes(
        first: LuxSurfaceTap,
        timeoutMillis: Long,
        slop: Float,
    ): Boolean =
        steps == first.steps &&
            touch == first.touch &&
            width == first.width &&
            timeMillis - first.timeMillis <= timeoutMillis &&
            (position - first.position).getDistance() <= slop
}

internal val LocalLuxDeviceClass = compositionLocalOf<LuxDeviceClass?> { null }

internal fun luxDeviceClass(
    layout: LuxUiLayout,
    configuration: Configuration,
    personalComputer: Boolean,
): LuxDeviceClass {
    val mode = configuration.uiMode and Configuration.UI_MODE_TYPE_MASK
    return when {
        layout == LuxUiLayout.Tv || mode == Configuration.UI_MODE_TYPE_TELEVISION -> LuxDeviceClass.Television
        personalComputer || configuration.touchscreen == Configuration.TOUCHSCREEN_NOTOUCH -> LuxDeviceClass.Desktop
        configuration.smallestScreenWidthDp >= TABLET_SMALLEST_WIDTH_DP -> LuxDeviceClass.Tablet
        else -> LuxDeviceClass.Phone
    }
}

@Composable
internal fun Modifier.luxSurfaceTaps(
    state: LuxChromeState,
    layout: LuxUiLayout,
    onTap: () -> Unit,
): Modifier {
    val context = LocalContext.current
    val configuration = LocalConfiguration.current
    val device =
        LocalLuxDeviceClass.current
            ?: luxDeviceClass(
                layout,
                configuration,
                context.packageManager.hasSystemFeature(PackageManager.FEATURE_PC),
            )
    val timeoutMillis = LocalViewConfiguration.current.doubleTapTimeoutMillis
    val slop = remember(context, configuration) { ViewConfiguration.get(context).scaledDoubleTapSlop.toFloat() }
    val tapped by rememberUpdatedState(onTap)
    return pointerInput(state, device, timeoutMillis, slop) {
        var first: LuxSurfaceTap? = null
        awaitEachGesture {
            val down = awaitFirstDown()
            down.consume()
            val up = waitForUpOrCancellation() ?: return@awaitEachGesture
            up.consume()
            tapped()
            val previous = first
            first = null
            if (state.menu.value.open) {
                state.send(LuxUiIntent.Back, 0, 0.0)
                return@awaitEachGesture
            }
            val tap =
                LuxSurfaceTap(
                    steps = if (up.position.x < size.width / 2f) -1 else 1,
                    touch = down.type == PointerType.Touch,
                    position = up.position,
                    width = size.width,
                    timeMillis = up.uptimeMillis,
                )
            val modes = state.modes.value
            if (!modes.ad.active && modes.error == null && state.seekTapPolicy().seeks(device, tap.touch)) {
                if (previous != null && tap.completes(previous, timeoutMillis, slop)) {
                    state.send(LuxUiIntent.SeekSteps, tap.steps, 0.0)
                    return@awaitEachGesture
                }
                first = tap
            }
            state.send(LuxUiIntent.ToggleControls, 0, 0.0)
        }
    }
}
