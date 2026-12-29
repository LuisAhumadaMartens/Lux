package cat.lux.compose

import androidx.compose.ui.unit.IntSize
import cat.lux.core.LuxUiAspectRatio
import cat.lux.core.LuxUiVideoFit
import org.junit.Assert.assertEquals
import org.junit.Test

class VideoSurfaceSizeTest {
    private val box = IntSize(101, 51)

    @Test
    fun containRoundsInwards() {
        assertEquals(IntSize(101, 33), fittedVideoSize(box, LuxUiAspectRatio(3, 1), LuxUiVideoFit.Contain))
        assertEquals(IntSize(28, 51), fittedVideoSize(box, LuxUiAspectRatio(9, 16), LuxUiVideoFit.Contain))
    }

    @Test
    fun coverRoundsOutwards() {
        assertEquals(IntSize(153, 51), fittedVideoSize(box, LuxUiAspectRatio(3, 1), LuxUiVideoFit.Cover))
        assertEquals(IntSize(101, 180), fittedVideoSize(box, LuxUiAspectRatio(9, 16), LuxUiVideoFit.Cover))
        assertEquals(IntSize(128, 51), fittedVideoSize(box, LuxUiAspectRatio(5, 2), LuxUiVideoFit.Cover))
    }

    @Test
    fun stretchUsesTheBoxForEitherPictureShape() {
        assertEquals(box, fittedVideoSize(box, LuxUiAspectRatio(3, 1), LuxUiVideoFit.Stretch))
        assertEquals(box, fittedVideoSize(box, LuxUiAspectRatio(9, 16), LuxUiVideoFit.Stretch))
    }

    @Test
    fun everyFitUsesTheBoxForEqualOrUnknownRatios() {
        for (fit in LuxUiVideoFit.entries) {
            assertEquals(box, fittedVideoSize(box, LuxUiAspectRatio(101, 51), fit))
            assertEquals(box, fittedVideoSize(box, null, fit))
        }
    }

    @Test
    fun everyFitReturnsZeroForAnEmptyBox() {
        for (fit in LuxUiVideoFit.entries) {
            assertEquals(IntSize.Zero, fittedVideoSize(IntSize(101, 0), LuxUiAspectRatio(9, 16), fit))
            assertEquals(IntSize.Zero, fittedVideoSize(IntSize(0, 51), LuxUiAspectRatio(9, 16), fit))
        }
    }
}
