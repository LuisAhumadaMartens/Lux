package cat.lux.session

import androidx.media3.common.C
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import cat.lux.core.LuxMediaErrorCode
import cat.lux.core.LuxPlayerError
import cat.lux.core.LuxTimeRange
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SessionSnapshotTest {
    @Test
    fun anOnDemandItemReportsItsPositionAndBuffer() {
        val snapshot =
            sessionSnapshot(
                state(paused = false),
                timeline(currentTime = 12.5, buffered = listOf(LuxTimeRange(10.0, 30.0))),
            )

        assertEquals(Player.STATE_READY, snapshot.state)
        assertEquals(12_500L, snapshot.positionMs)
        assertEquals(30_000L, snapshot.bufferedMs)
        assertEquals(120_000L, snapshot.durationMs)
        assertTrue(snapshot.seekable)
        assertFalse(snapshot.live)
    }

    @Test
    fun aLiveWindowIsReportedFromItsStart() {
        val snapshot =
            sessionSnapshot(
                state(),
                timeline(
                    currentTime = 1_050.0,
                    duration = Double.POSITIVE_INFINITY,
                    seekable = listOf(LuxTimeRange(1_000.0, 1_060.0)),
                ),
            )

        assertTrue(snapshot.live)
        assertTrue(snapshot.seekable)
        assertEquals(1_000.0, snapshot.windowStartSeconds, 0.0)
        assertEquals(50_000L, snapshot.positionMs)
        assertEquals(60_000L, snapshot.durationMs)
    }

    @Test
    fun liveWithoutAWindowCannotSeek() {
        val snapshot =
            sessionSnapshot(
                state(),
                timeline(duration = Double.POSITIVE_INFINITY, seekable = emptyList()),
            )

        assertFalse(snapshot.seekable)
        assertEquals(C.TIME_UNSET, snapshot.durationMs)
    }

    @Test
    fun anUnknownDurationStaysUnset() {
        val snapshot = sessionSnapshot(state(readyState = 0), timeline(duration = Double.NaN, seekable = emptyList()))

        assertEquals(Player.STATE_BUFFERING, snapshot.state)
        assertEquals(C.TIME_UNSET, snapshot.durationMs)
        assertEquals(0L, snapshot.positionMs)
    }

    @Test
    fun theElementStateMapsToThePlayerState() {
        assertEquals(Player.STATE_IDLE, sessionSnapshot(state(source = ""), timeline()).state)
        assertEquals(Player.STATE_ENDED, sessionSnapshot(state(ended = true), timeline()).state)
        assertEquals(Player.STATE_BUFFERING, sessionSnapshot(state(seeking = true), timeline()).state)
        assertEquals(Player.STATE_BUFFERING, sessionSnapshot(state(readyState = 2), timeline()).state)
        val failed = state().copy(error = LuxPlayerError(LuxMediaErrorCode.Decode.value, "LUX-3001"))
        assertEquals(Player.STATE_IDLE, sessionSnapshot(failed, timeline()).state)
        assertFalse(sessionSnapshot(failed, timeline()).seekable)
    }

    @Test
    fun errorsKeepTheirKind() {
        assertEquals(PlaybackException.ERROR_CODE_IO_UNSPECIFIED, playbackErrorCode(LuxMediaErrorCode.Network))
        assertEquals(PlaybackException.ERROR_CODE_DECODING_FAILED, playbackErrorCode(LuxMediaErrorCode.Decode))
        assertEquals(PlaybackException.ERROR_CODE_UNSPECIFIED, playbackErrorCode(null))
    }
}
