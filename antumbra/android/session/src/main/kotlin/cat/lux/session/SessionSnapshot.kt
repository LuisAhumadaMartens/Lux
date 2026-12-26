package cat.lux.session

import androidx.media3.common.C
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import cat.lux.core.LuxMediaErrorCode
import cat.lux.core.LuxPlaybackState
import cat.lux.core.LuxTimeline

internal data class SessionSnapshot(
    val state: Int,
    val hasItem: Boolean,
    val positionMs: Long,
    val bufferedMs: Long,
    val durationMs: Long,
    val windowStartSeconds: Double,
    val live: Boolean,
    val seekable: Boolean,
)

internal fun sessionSnapshot(playback: LuxPlaybackState, timeline: LuxTimeline): SessionSnapshot {
    val hasItem = playback.source.isNotEmpty()
    val live = timeline.duration == Double.POSITIVE_INFINITY
    val windowStart = if (live) timeline.seekable.firstOrNull()?.start ?: 0.0 else 0.0
    val windowEnd =
        when {
            live -> timeline.seekable.lastOrNull()?.end
            timeline.duration.isFinite() -> timeline.duration
            else -> null
        }
    val durationMs = windowEnd?.let { milliseconds(it - windowStart) } ?: C.TIME_UNSET
    val elapsed = milliseconds(timeline.currentTime - windowStart)
    val positionMs = if (durationMs == C.TIME_UNSET) elapsed else elapsed.coerceAtMost(durationMs)
    val bufferedRange =
        timeline.buffered.firstOrNull { timeline.currentTime >= it.start && timeline.currentTime <= it.end }
    val bufferedEnd = bufferedRange?.let { milliseconds(it.end - windowStart) } ?: positionMs
    val bufferedMs = if (durationMs == C.TIME_UNSET) bufferedEnd else bufferedEnd.coerceAtMost(durationMs)
    val state =
        when {
            !hasItem || playback.error != null -> Player.STATE_IDLE
            playback.ended -> Player.STATE_ENDED
            playback.seeking || playback.readyState < HAVE_FUTURE_DATA -> Player.STATE_BUFFERING
            else -> Player.STATE_READY
        }
    return SessionSnapshot(
        state = state,
        hasItem = hasItem,
        positionMs = positionMs,
        bufferedMs = bufferedMs.coerceAtLeast(positionMs),
        durationMs = durationMs,
        windowStartSeconds = windowStart,
        live = live,
        seekable =
            hasItem && playback.error == null && timeline.seekable.isNotEmpty() &&
                durationMs != C.TIME_UNSET && durationMs > 0,
    )
}

internal fun playbackErrorCode(code: LuxMediaErrorCode?): Int =
    when (code) {
        LuxMediaErrorCode.Network -> PlaybackException.ERROR_CODE_IO_UNSPECIFIED
        LuxMediaErrorCode.Decode -> PlaybackException.ERROR_CODE_DECODING_FAILED
        LuxMediaErrorCode.SourceNotSupported -> PlaybackException.ERROR_CODE_PARSING_CONTAINER_UNSUPPORTED
        else -> PlaybackException.ERROR_CODE_UNSPECIFIED
    }

private fun milliseconds(seconds: Double): Long =
    if (seconds.isFinite()) (seconds * MILLIS_PER_SECOND).toLong().coerceAtLeast(0) else 0

private const val HAVE_FUTURE_DATA = 3
private const val MILLIS_PER_SECOND = 1000.0
