package cat.lux.core

import android.graphics.ImageFormat
import android.media.ImageReader
import android.media.MediaCodecList
import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.util.concurrent.atomic.AtomicInteger
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxPlayerPlaybackTest {
    private fun <T> onMain(block: () -> T): T {
        var outcome: Result<T>? = null
        InstrumentationRegistry.getInstrumentation().runOnMainSync { outcome = runCatching(block) }
        return outcome!!.getOrThrow()
    }

    private fun asset(name: String): ByteArray =
        InstrumentationRegistry.getInstrumentation().context.assets.open(name).use { it.readBytes() }

    private fun awaitOnMain(player: LuxPlayer, what: String, condition: (LuxPlayer) -> Boolean) {
        val deadline = SystemClock.elapsedRealtime() + TIMEOUT_MILLIS
        while (SystemClock.elapsedRealtime() < deadline) {
            if (onMain { condition(player) }) {
                return
            }
            SystemClock.sleep(POLL_MILLIS)
        }
        val state = onMain {
            "currentTime=${player.currentTime} duration=${player.duration} " +
                "readyState=${player.readyState} paused=${player.paused} " +
                "error=${player.error?.code}/${player.error?.detail}"
        }
        fail("Timed out waiting for $what: $state")
    }

    @Test
    fun playsAnMp4OverHttpIntoASurfaceToTheEnd() {
        val frames = AtomicInteger()
        val thread = HandlerThread("lux-frames").apply { start() }
        try {
            ImageReader.newInstance(WIDTH, HEIGHT, ImageFormat.PRIVATE, IMAGES).use { reader ->
                reader.setOnImageAvailableListener(
                    { source ->
                        source.acquireLatestImage()?.use { frames.incrementAndGet() }
                    },
                    Handler(thread.looper),
                )
                LuxMediaServer(mapOf("/video.mp4" to asset("h264_high_bframes.mp4"))).use { server ->
                    val player = onMain { LuxPlayer() }
                    try {
                        onMain {
                            player.setVideoSurface(reader.surface)
                            player.source = server.url("/video.mp4")
                            player.play()
                        }
                        awaitOnMain(player, "the end of the video") { it.ended }
                        onMain {
                            assertNull(player.error)
                            assertEquals(VIDEO_SECONDS, player.duration, TOLERANCE_SECONDS)
                            assertEquals(VIDEO_SECONDS, player.currentTime, TOLERANCE_SECONDS)
                            player.setVideoSurface(null)
                        }
                        assertTrue("No frame reached the surface", frames.get() > 0)
                    } finally {
                        onMain { player.close() }
                    }
                }
            }
        } finally {
            thread.quitSafely()
        }
    }

    @Test
    fun playsAudioOverHttpToTheEnd() {
        LuxMediaServer(mapOf("/audio.m4a" to asset("aac_lc.m4a"))).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                onMain {
                    player.source = server.url("/audio.m4a")
                    player.play()
                }
                awaitOnMain(player, "the end of the audio") { it.ended }
                onMain { assertNull(player.error) }
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun playsPcmFromAMovToTheEnd() {
        LuxMediaServer(mapOf("/pcm.mov" to asset("pcm_s16le.mov"))).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                onMain {
                    player.source = server.url("/pcm.mov")
                    player.play()
                }
                awaitOnMain(player, "the end of the PCM audio") { it.ended || it.error != null }
                onMain {
                    assertNull(player.error)
                    assertEquals(AUDIO_SECONDS, player.currentTime, TOLERANCE_SECONDS)
                }
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun playsAlacOnlyWhereTheDeviceListsADecoder() {
        val listed = MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.any { codec ->
            !codec.isEncoder && codec.supportedTypes.any { it.equals("audio/alac", ignoreCase = true) }
        }
        LuxMediaServer(mapOf("/alac.m4a" to asset("alac.m4a"))).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                onMain {
                    player.source = server.url("/alac.m4a")
                    player.play()
                }
                awaitOnMain(player, "the end of the ALAC audio or an error") { it.ended || it.error != null }
                onMain {
                    if (listed) {
                        assertNull(player.error)
                    } else {
                        assertNotNull(player.error)
                    }
                }
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun aMissingFileIsReportedAsAnError() {
        LuxMediaServer(emptyMap()).use { server ->
            val player = onMain { LuxPlayer() }
            try {
                onMain { player.source = server.url("/missing.mp4") }
                awaitOnMain(player, "an error") { it.error != null }
                onMain { assertNotNull(player.error?.detail) }
            } finally {
                onMain { player.close() }
            }
        }
    }

    private companion object {
        const val WIDTH = 160
        const val HEIGHT = 96
        const val IMAGES = 4
        const val VIDEO_SECONDS = 2.0
        const val AUDIO_SECONDS = 1.0
        const val TOLERANCE_SECONDS = 0.25
        const val TIMEOUT_MILLIS = 30_000L
        const val POLL_MILLIS = 50L
    }
}
