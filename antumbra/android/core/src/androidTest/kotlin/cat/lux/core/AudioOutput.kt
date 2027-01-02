package cat.lux.core

import android.os.SystemClock
import cat.lux.port.LuxAudioTrack
import org.junit.Assert.assertTrue

private const val TIMEOUT_MS = 60_000L
private const val RETRY_MS = 100L

internal fun awaitAudioOutput(sampleRate: Int, channelCount: Int) {
    val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MS
    var track = LuxAudioTrack.create(sampleRate, channelCount)
    while (track == null) {
        assertTrue(
            "the platform never let this package open an AudioTrack",
            SystemClock.elapsedRealtime() < deadline,
        )
        SystemClock.sleep(RETRY_MS)
        track = LuxAudioTrack.create(sampleRate, channelCount)
    }
    track.release()
}
