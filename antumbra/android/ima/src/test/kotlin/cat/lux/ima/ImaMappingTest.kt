package cat.lux.ima

import cat.lux.LuxUiAdEvent
import cat.lux.LuxUiAdFlag
import cat.lux.core.LuxClientSideAdBreak
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ImaMappingTest {
    private val breaks = imaBreaks(listOf(-1f, 15f, 0f, 15f, Float.NaN))

    @Test
    fun cuePointsBecomeOrderedBreaksWithThePostRollLast() {
        assertEquals(
            listOf(
                LuxClientSideAdBreak("ima-cue-0", 0.0),
                LuxClientSideAdBreak("ima-cue-1", 15.0),
                LuxClientSideAdBreak("ima-cue-2", Double.POSITIVE_INFINITY),
            ),
            breaks,
        )
    }

    @Test
    fun aPodIsMatchedToItsCuePoint() {
        assertEquals("ima-cue-0", imaBreakId(breaks, 0.0, 0))
        assertEquals("ima-cue-1", imaBreakId(breaks, 15.4, 1))
        assertEquals("ima-cue-2", imaBreakId(breaks, -1.0, -1))
        assertEquals("ima-pod-3", imaBreakId(breaks, 60.0, 3))
        assertEquals("ima-pod-0", imaBreakId(emptyList(), 0.0, 0))
    }

    @Test
    fun theSdkOwnsTheAdUiAndTheSkipControl() {
        val event = imaUiEvent(LuxUiAdEvent.AdStart, ImaAdFacts(adPosition = 2, totalAds = 3))

        assertEquals(setOf(LuxUiAdFlag.ProviderRendersUi, LuxUiAdFlag.ProviderOwnsSkip), event.flags)
        assertEquals(1, event.podPosition)
        assertEquals(3, event.podSize)
        assertTrue(event.skipOffsetSeconds.isNaN())
    }

    @Test
    fun aSkippableAdCarriesItsOffset() {
        val event =
            imaUiEvent(LuxUiAdEvent.SkippableStateChange, ImaAdFacts(skippable = true, skipOffsetSeconds = 5.0))

        assertTrue(LuxUiAdFlag.Skippable in event.flags)
        assertEquals(5.0, event.skipOffsetSeconds, 0.0)
    }
}
