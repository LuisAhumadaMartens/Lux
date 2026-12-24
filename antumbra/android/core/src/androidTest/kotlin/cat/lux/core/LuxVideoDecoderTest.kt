package cat.lux.core

import android.graphics.ImageFormat
import android.media.ImageReader
import android.media.MediaCodec
import android.media.MediaCodecInfo.CodecCapabilities
import android.media.MediaCodecList
import android.media.MediaFormat
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import android.view.Surface
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.port.LuxFrameRate
import java.util.concurrent.atomic.AtomicInteger
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

private const val MIME = "video/avc"
private const val WIDTH = 320
private const val HEIGHT = 240
private const val FRAMES = 60
private const val FRAME_US = 33_333L
private const val TIMEOUT_MS = 60_000L
private const val SETTLE_MS = 500L

private class Clip(
    val units: Array<ByteArray>,
    val presentationUs: LongArray,
    val keyFrames: BooleanArray,
    val config: ByteArray,
)

private class Screen : AutoCloseable {
    private val thread = HandlerThread("lux-video-screen").apply { start() }
    private val reader = ImageReader.newInstance(WIDTH, HEIGHT, ImageFormat.YUV_420_888, 4)
    val images = AtomicInteger()
    val surface: Surface = reader.surface

    init {
        reader.setOnImageAvailableListener(
            { source ->
                source.acquireNextImage()?.use { images.incrementAndGet() }
            },
            Handler(thread.looper),
        )
    }

    override fun close() {
        reader.close()
        thread.quitSafely()
    }
}

@RunWith(AndroidJUnit4::class)
class LuxVideoDecoderTest {
    @Test
    fun decodesRendersFlushesAndSwapsSurfaces() {
        val clip = encode()
        Screen().use { first ->
            Screen().use { second ->
                val session = create(decoderName(), first.surface, clip)
                assertNotEquals(0L, session)
                try {
                    playToTheEnd(session)
                    await("frames on the first surface") { first.images.get() >= FRAMES / 2 }

                    val beforeRestart = first.images.get()
                    assertTrue(nativeRestart(session))
                    playToTheEnd(session)
                    await("frames after a flush") {
                        first.images.get() >= beforeRestart + FRAMES / 2
                    }

                    assertTrue(nativeSetSurface(session, second.surface))
                    SystemClock.sleep(SETTLE_MS)
                    val leftBehind = first.images.get()
                    assertTrue(nativeRestart(session))
                    playToTheEnd(session)
                    await("frames on the second surface") { second.images.get() >= FRAMES / 2 }
                    assertEquals(leftBehind, first.images.get())

                    assertTrue(nativeSetSurface(session, null))
                    SystemClock.sleep(SETTLE_MS)
                    val detached = second.images.get()
                    assertTrue(nativeRestart(session))
                    playToTheEnd(session)
                    SystemClock.sleep(SETTLE_MS)
                    assertEquals(detached, second.images.get())
                } finally {
                    nativeDestroy(session)
                }
            }
        }
    }

    @Test
    fun asksASurfaceForAFrameRateFromAndroid11() {
        val supported = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
        val screen = Screen()
        screen.use {
            assertEquals(supported, LuxFrameRate.request(screen.surface, 30_000f / 1_001f, false))
            assertEquals(supported, LuxFrameRate.request(screen.surface, 60f, true))
            assertEquals(supported, LuxFrameRate.request(screen.surface, 0f, false))
            screen.surface.release()
            assertFalse(LuxFrameRate.request(screen.surface, 30f, false))
        }
    }

    @Test
    fun refusesADecoderThatDoesNotExist() {
        Screen().use { screen ->
            assertEquals(0L, create("c2.lux.missing", screen.surface, encode()))
        }
    }

    private fun create(name: String, surface: Surface, clip: Clip): Long = nativeCreate(
        name,
        surface,
        clip.units,
        clip.presentationUs,
        clip.keyFrames,
        clip.config,
        WIDTH,
        HEIGHT,
    )

    private fun playToTheEnd(session: Long) {
        await("the end of the stream") {
            assertEquals("", nativeError(session))
            nativeFinished(session)
        }
        assertEquals(FRAMES, nativeDecoded(session))
    }

    private fun await(what: String, done: () -> Boolean) {
        val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MS
        while (!done()) {
            assertTrue("timed out waiting for $what", SystemClock.elapsedRealtime() < deadline)
            SystemClock.sleep(10)
        }
    }

    private fun decoderName(): String = softwareCodec(encoder = false)
        ?: MediaCodecList(MediaCodecList.REGULAR_CODECS)
            .findDecoderForFormat(MediaFormat.createVideoFormat(MIME, WIDTH, HEIGHT))

    private fun softwareCodec(encoder: Boolean): String? =
        MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.firstOrNull { codec ->
            codec.isEncoder == encoder &&
                codec.supportedTypes.any { it.equals(MIME, ignoreCase = true) } &&
                (codec.name.startsWith("c2.android.") || codec.name.startsWith("OMX.google."))
        }?.name

    private fun encode(): Clip {
        val format = MediaFormat.createVideoFormat(MIME, WIDTH, HEIGHT).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, CodecCapabilities.COLOR_FormatYUV420Flexible)
            setInteger(MediaFormat.KEY_BIT_RATE, 500_000)
            setInteger(MediaFormat.KEY_FRAME_RATE, 30)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1)
        }
        val encoder = softwareCodec(encoder = true)?.let { MediaCodec.createByCodecName(it) }
            ?: MediaCodec.createEncoderByType(MIME)
        val units = mutableListOf<ByteArray>()
        val times = mutableListOf<Long>()
        val keys = mutableListOf<Boolean>()
        var config = ByteArray(0)
        try {
            encoder.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            encoder.start()
            val info = MediaCodec.BufferInfo()
            var submitted = 0
            var finished = false
            val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MS
            while (!finished) {
                assertTrue("the encoder stalled", SystemClock.elapsedRealtime() < deadline)
                if (submitted <= FRAMES) {
                    submitted += submit(encoder, submitted)
                }
                val index = encoder.dequeueOutputBuffer(info, 10_000)
                if (index < 0) {
                    continue
                }
                val buffer = checkNotNull(encoder.getOutputBuffer(index))
                buffer.position(info.offset)
                buffer.limit(info.offset + info.size)
                val bytes = ByteArray(info.size).also { buffer.get(it) }
                if (info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0) {
                    config = bytes
                } else if (bytes.isNotEmpty()) {
                    units.add(bytes)
                    times.add(info.presentationTimeUs)
                    keys.add(info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME != 0)
                }
                finished = info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0
                encoder.releaseOutputBuffer(index, false)
            }
            encoder.stop()
        } finally {
            encoder.release()
        }
        assertEquals(FRAMES, units.size)
        return Clip(units.toTypedArray(), times.toLongArray(), keys.toBooleanArray(), config)
    }

    private fun submit(encoder: MediaCodec, frame: Int): Int {
        val index = encoder.dequeueInputBuffer(10_000)
        if (index < 0) {
            return 0
        }
        if (frame == FRAMES) {
            encoder.queueInputBuffer(
                index,
                0,
                0,
                frame * FRAME_US,
                MediaCodec.BUFFER_FLAG_END_OF_STREAM,
            )
            return 1
        }
        val image = checkNotNull(encoder.getInputImage(index))
        image.planes.forEachIndexed { plane, data ->
            val value = if (plane == 0) (16 + frame * 3).toByte() else 128.toByte()
            val buffer = data.buffer
            for (position in buffer.position() until buffer.limit()) {
                buffer.put(position, value)
            }
        }
        encoder.queueInputBuffer(index, 0, WIDTH * HEIGHT * 3 / 2, frame * FRAME_US, 0)
        return 1
    }

    private external fun nativeCreate(
        decoderName: String,
        surface: Surface,
        units: Array<ByteArray>,
        presentationUs: LongArray,
        keyFrames: BooleanArray,
        codecConfig: ByteArray,
        width: Int,
        height: Int,
    ): Long

    private external fun nativeSetSurface(session: Long, surface: Surface?): Boolean

    private external fun nativeRestart(session: Long): Boolean

    private external fun nativeDecoded(session: Long): Int

    private external fun nativeFinished(session: Long): Boolean

    private external fun nativeError(session: Long): String

    private external fun nativeDestroy(session: Long)

    private companion object {
        init {
            System.loadLibrary("lux_android_video_test")
        }
    }
}
