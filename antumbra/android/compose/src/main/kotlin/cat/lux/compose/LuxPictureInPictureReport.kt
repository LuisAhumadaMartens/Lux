package cat.lux.compose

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
        val listener =
            Consumer<PictureInPictureModeChangedInfo> { info ->
                ui.reportPictureInPicture(info.isInPictureInPictureMode)
            }
        provider.addOnPictureInPictureModeChangedListener(listener)
        ui.reportPictureInPicture(activity.isInPictureInPictureMode)
        onDispose { provider.removeOnPictureInPictureModeChangedListener(listener) }
    }
}

private fun LuxUi.reportPictureInPicture(active: Boolean) {
    if (isClosed || active == (modes.value.presentation == LuxUiPresentation.PictureInPicture)) {
        return
    }
    notifyPresentation(if (active) LuxUiPresentation.PictureInPicture else LuxUiPresentation.Inline)
}
