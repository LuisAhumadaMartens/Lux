package cat.lux.core

import android.media.MediaCodec
import android.media.MediaCodecInfo.CodecProfileLevel
import android.media.MediaFormat
import android.os.SystemClock
import androidx.test.ext.junit.runners.AndroidJUnit4
import java.nio.ByteOrder
import kotlin.math.PI
import kotlin.math.sin
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

private const val AAC = "audio/mp4a-latm"
private const val SAMPLE_RATE = 48_000
private const val CHANNELS = 2
private const val BIT_RATE = 128_000
private const val TONE_HZ = 440.0
private const val CLIP_FRAMES = SAMPLE_RATE
private const val TIMEOUT_MS = 60_000L
private const val DEQUEUE_US = 10_000L

private class Tone(
    val units: Array<ByteArray>,
    val presentationUs: LongArray,
    val config: ByteArray,
)

@RunWith(AndroidJUnit4::class)
class LuxAudioDecoderTest {
    @Test
    fun decodesAndPlaysThroughAudioTrackAndAgainAfterAFlush() {
        System.loadLibrary("lux_android_audio_test")
        val tone = encode()
        awaitAudioOutput(SAMPLE_RATE, CHANNELS)
        val session = nativeStart(tone.units, tone.presentationUs, tone.config)
        assertNotEquals(0L, session)
        try {
            expectPlayback(session)
            assertTrue(nativeFlush(session))
            expectPlayback(session)
        } finally {
            nativeStop(session)
        }
    }

    private fun expectPlayback(session: Long) {
        var latency = -1L
        val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MS
        while (!nativeDrained(session)) {
            assertEquals("", nativeError(session))
            latency = maxOf(latency, nativeLatencyMicros(session))
            assertTrue("playback stalled", SystemClock.elapsedRealtime() < deadline)
            SystemClock.sleep(10)
        }
        assertEquals("", nativeError(session))
        assertTrue("decoded ${nativeDecodedFrames(session)}", nativeDecodedFrames(session) >= CLIP_FRAMES)
        assertTrue("latency $latency", latency >= 0)
    }

    private fun encode(): Tone {
        val format = MediaFormat.createAudioFormat(AAC, SAMPLE_RATE, CHANNELS).apply {
            setInteger(MediaFormat.KEY_AAC_PROFILE, CodecProfileLevel.AACObjectLC)
            setInteger(MediaFormat.KEY_BIT_RATE, BIT_RATE)
        }
        val encoder = MediaCodec.createEncoderByType(AAC)
        val units = mutableListOf<ByteArray>()
        val times = mutableListOf<Long>()
        var config = ByteArray(0)
        try {
            encoder.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            encoder.start()
            val info = MediaCodec.BufferInfo()
            var frame = 0
            var inputDone = false
            var outputDone = false
            val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MS
            while (!outputDone) {
                assertTrue("encoding stalled", SystemClock.elapsedRealtime() < deadline)
                val input = if (inputDone) -1 else encoder.dequeueInputBuffer(DEQUEUE_US)
                if (input >= 0) {
                    val buffer = checkNotNull(encoder.getInputBuffer(input)).order(ByteOrder.nativeOrder())
                    buffer.clear()
                    val presentationUs = frame * 1_000_000L / SAMPLE_RATE
                    while (frame < CLIP_FRAMES && buffer.remaining() >= CHANNELS * Short.SIZE_BYTES) {
                        val value = (sin(2 * PI * TONE_HZ * frame / SAMPLE_RATE) * 8_000).toInt().toShort()
                        repeat(CHANNELS) { buffer.putShort(value) }
                        frame += 1
                    }
                    inputDone = frame == CLIP_FRAMES
                    val flags = if (inputDone) MediaCodec.BUFFER_FLAG_END_OF_STREAM else 0
                    encoder.queueInputBuffer(input, 0, buffer.position(), presentationUs, flags)
                }
                val output = encoder.dequeueOutputBuffer(info, DEQUEUE_US)
                if (output >= 0) {
                    val buffer = checkNotNull(encoder.getOutputBuffer(output))
                    buffer.limit(info.offset + info.size)
                    buffer.position(info.offset)
                    val bytes = ByteArray(info.size).also { buffer.get(it) }
                    if (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0) {
                        config = bytes
                    } else if (bytes.isNotEmpty()) {
                        units.add(bytes)
                        times.add(info.presentationTimeUs)
                    }
                    outputDone = info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0
                    encoder.releaseOutputBuffer(output, false)
                }
            }
        } finally {
            encoder.release()
        }
        assertTrue("no codec configuration", config.isNotEmpty())
        return Tone(units.toTypedArray(), times.toLongArray(), config)
    }

    private external fun nativeStart(units: Array<ByteArray>, presentationUs: LongArray, config: ByteArray): Long

    private external fun nativeDecodedFrames(session: Long): Long

    private external fun nativeDrained(session: Long): Boolean

    private external fun nativeLatencyMicros(session: Long): Long

    private external fun nativeError(session: Long): String

    private external fun nativeFlush(session: Long): Boolean

    private external fun nativeStop(session: Long)
}
