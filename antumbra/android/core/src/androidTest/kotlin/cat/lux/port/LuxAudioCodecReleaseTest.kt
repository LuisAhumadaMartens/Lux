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
private const val INPUT_BYTES = 160
private const val INPUT_DURATION_US = 20_000L
private const val SETTLE_MS = 50L
private const val TIMEOUT_MS = 5_000L

@RunWith(AndroidJUnit4::class)
class LuxAudioCodecReleaseTest {
    @Test
    fun releaseWithOutputCallbacksQueuedLeavesTheFreedCodecAlone() {
        repeat(ROUNDS) {
            releaseBehindQueuedMessages { codec ->
                val silence = ByteBuffer.allocateDirect(INPUT_BYTES)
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
            LuxAudioCodec.create("", "audio/g711-alaw", 8_000, 1, false, emptyArray(), 0L),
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
