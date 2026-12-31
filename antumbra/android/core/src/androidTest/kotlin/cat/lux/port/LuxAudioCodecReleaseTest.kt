package cat.lux.port

import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import androidx.test.ext.junit.runners.AndroidJUnit4
import java.nio.ByteBuffer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

private const val OK = 0
private const val ROUNDS = 50
private const val INPUTS = 4
private const val INPUT_DURATION_US = 23_220L
private const val AAC = "audio/mp4a-latm"
private const val SAMPLE_RATE = 44_100
private const val SETTLE_MS = 50L
private const val TIMEOUT_MS = 5_000L

private val monoLowComplexity = byteArrayOf(0x12, 0x08)
private val silentFrame = byteArrayOf(0x00, 0xc8.toByte(), 0x00, 0x80.toByte(), 0x23, 0x80.toByte())

@RunWith(AndroidJUnit4::class)
class LuxAudioCodecReleaseTest {
    @Test
    fun releaseWithOutputCallbacksQueuedLeavesTheFreedCodecAlone() {
        repeat(ROUNDS) {
            releaseBehindQueuedMessages { codec ->
                val silence = ByteBuffer.allocateDirect(silentFrame.size)
                silence.put(silentFrame).flip()
                val accepted = (0 until INPUTS).count { index ->
                    codec.queueInput(index, silence.duplicate(), index * INPUT_DURATION_US, false) == OK
                }
                assertTrue("no input was accepted", accepted > 0)
            }
        }
    }

    @Test
    fun releaseWithARestartQueuedDoesNotStartTheFreedCodec() {
        repeat(ROUNDS) {
            releaseBehindQueuedMessages { codec -> assertEquals(OK, codec.flush(1L)) }
        }
    }

    private fun releaseBehindQueuedMessages(enqueue: (LuxAudioCodec) -> Unit) {
        val codec = checkNotNull(
            LuxAudioCodec.create("", AAC, SAMPLE_RATE, 1, false, arrayOf(monoLowComplexity), 0L),
        )
        val handler = codec.field("handler") as Handler
        val thread = codec.field("thread") as HandlerThread
        val held = CountDownLatch(1)
        val proceed = CountDownLatch(1)
        try {
            assertEquals(OK, codec.start())
            SystemClock.sleep(SETTLE_MS)
            handler.post {
                held.countDown()
                proceed.await(TIMEOUT_MS, TimeUnit.MILLISECONDS)
            }
            assertTrue(held.await(TIMEOUT_MS, TimeUnit.MILLISECONDS))
            enqueue(codec)
            SystemClock.sleep(SETTLE_MS)
            assertFalse("nothing is queued behind the held thread", handler.looper.queue.isIdle)
        } finally {
            codec.release()
            proceed.countDown()
        }
        thread.join(TIMEOUT_MS)
        assertFalse("the callback thread did not finish", thread.isAlive)
    }

    private fun LuxAudioCodec.field(name: String): Any? =
        LuxAudioCodec::class.java.getDeclaredField(name).apply { isAccessible = true }.get(this)
}
