package cat.lux.session

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class PictureInPictureRulesTest {
    @Test
    fun theAspectRatioStaysWithinThePlatformLimits() {
        assertEquals(AspectRatio(16, 9), pictureInPictureAspect(16, 9))
        assertEquals(AspectRatio(239, 100), pictureInPictureAspect(239, 100))
        assertEquals(AspectRatio(239, 100), pictureInPictureAspect(32, 9))
        assertEquals(AspectRatio(100, 239), pictureInPictureAspect(9, 32))
        assertEquals(AspectRatio(16, 9), pictureInPictureAspect(0, 9))
        assertEquals(AspectRatio(239, 100), pictureInPictureAspect(Int.MAX_VALUE, 1))
    }

    @Test
    fun automaticEntryNeedsTheSettingAndPlayingMedia() {
        val playing = state(paused = false)

        assertTrue(entersAutomatically(playing, enabled = true, autoEnter = true, adBreakActive = false))
        assertFalse(entersAutomatically(playing, enabled = false, autoEnter = true, adBreakActive = false))
        assertFalse(entersAutomatically(playing, enabled = true, autoEnter = false, adBreakActive = false))
        assertFalse(entersAutomatically(playing, enabled = true, autoEnter = true, adBreakActive = true))
        assertFalse(entersAutomatically(state(), enabled = true, autoEnter = true, adBreakActive = false))
        assertFalse(
            entersAutomatically(state(source = "", paused = false), enabled = true, autoEnter = true, adBreakActive = false),
        )
    }

    @Test
    fun aHeldRequestIsReleasedOnce() {
        val request = HeldRequest()
        request.hold()
        request.onPlaybackState(state())

        assertTrue(request.release())
        assertFalse(request.release())
    }

    @Test
    fun aHeldRequestIsDroppedWhenPlaybackBecomesUnavailable() {
        val request = HeldRequest()
        request.hold()
        request.onPlaybackState(state(source = ""))
        request.onPlaybackState(state())

        assertFalse(request.release())
    }
}
