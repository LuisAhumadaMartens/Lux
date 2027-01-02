package cat.lux.compose

import android.view.View
import androidx.compose.ui.unit.IntSize
import cat.lux.core.LuxUiAspectRatio
import cat.lux.core.LuxUiVideoFit
import kotlin.math.ceil

internal fun fittedVideoSize(box: IntSize, ratio: LuxUiAspectRatio?, fit: LuxUiVideoFit): IntSize {
    if (box.width <= 0 || box.height <= 0) return IntSize.Zero
    if (fit == LuxUiVideoFit.Stretch || ratio == null || ratio.width <= 0 || ratio.height <= 0) return box

    val widthAtBoxHeight = box.height.toDouble() * ratio.width / ratio.height
    val heightAtBoxWidth = box.width.toDouble() * ratio.height / ratio.width
    val pictureIsWider = widthAtBoxHeight > box.width

    return when (fit) {
        LuxUiVideoFit.Contain -> if (pictureIsWider) {
            IntSize(box.width, heightAtBoxWidth.toInt().coerceIn(1, box.height))
        } else {
            IntSize(widthAtBoxHeight.toInt().coerceIn(1, box.width), box.height)
        }
        LuxUiVideoFit.Cover -> if (pictureIsWider) {
            IntSize(ceil(widthAtBoxHeight).toInt().coerceAtMost(View.MEASURED_SIZE_MASK), box.height)
        } else {
            IntSize(box.width, ceil(heightAtBoxWidth).toInt().coerceAtMost(View.MEASURED_SIZE_MASK))
        }
        LuxUiVideoFit.Stretch -> box
    }
}
