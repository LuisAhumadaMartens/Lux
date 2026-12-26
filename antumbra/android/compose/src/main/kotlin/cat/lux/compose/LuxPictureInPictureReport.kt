package cat.lux.compose

import android.os.Handler
import android.os.Looper
import androidx.activity.compose.LocalActivity
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.core.app.OnPictureInPictureModeChangedProvider
import androidx.core.app.PictureInPictureModeChangedInfo
import androidx.core.util.Consumer
import cat.lux.LuxUiPresentation
import cat.lux.core.LuxUi

@Composable
internal fun LuxPictureInPictureReport(ui: LuxUi) {
    val activity = LocalActivity.current ?: return
    val provider = activity as? OnPictureInPictureModeChangedProvider ?: return
    DisposableEffect(ui, activity) {
        val reports = Handler(Looper.getMainLooper())
        val listener =
            Consumer<PictureInPictureModeChangedInfo> { info ->
                val active = info.isInPictureInPictureMode
                reports.post { ui.reportPictureInPicture(active) }
            }
        provider.addOnPictureInPictureModeChangedListener(listener)
        ui.reportPictureInPicture(activity.isInPictureInPictureMode)
        onDispose {
            provider.removeOnPictureInPictureModeChangedListener(listener)
            reports.removeCallbacksAndMessages(null)
        }
    }
}

private fun LuxUi.reportPictureInPicture(active: Boolean) {
    if (isClosed || active == (modes.value.presentation == LuxUiPresentation.PictureInPicture)) {
        return
    }
    notifyPresentation(if (active) LuxUiPresentation.PictureInPicture else LuxUiPresentation.Inline)
}
