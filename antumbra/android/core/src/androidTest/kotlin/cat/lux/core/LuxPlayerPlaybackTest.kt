package cat.lux.core

import android.graphics.ImageFormat
import android.media.ImageReader
import android.os.Handler
import android.os.HandlerThread
import android.os.SystemClock
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxEvent
import cat.lux.LuxEventType
import cat.lux.testing.LuxMediaServer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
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
        withVideo("h264_high_bframes.mp4", WIDTH, HEIGHT) { player, frames ->
            awaitOnMain(player, "the end of the video") { it.ended }
            onMain {
                assertNull(player.error)
                assertEquals(VIDEO_SECONDS, player.duration, TOLERANCE_SECONDS)
                assertEquals(VIDEO_SECONDS, player.currentTime, TOLERANCE_SECONDS)
            }
            assertTrue("No frame reached the surface", frames.get() > 0)
        }
    }

    @Test
    fun seekWhilePlayingReachesTheTargetAndThenTheEnd() {
        withVideo("conformance/frame_numbered.mp4", 640, 360) { player, frames ->
            val trace = mutableListOf<LuxEvent>()
            var framesAtSeekCompletion = 0
            onMain {
                player.listener = LuxPlayerListener { entry ->
                    if (entry is LuxQueueEntry.Event) {
                        when (entry.event.type) {
                            LuxEventType.Seeking, LuxEventType.Ended -> trace.add(entry.event)
                            LuxEventType.Seeked -> {
                                framesAtSeekCompletion = frames.get()
                                trace.add(entry.event)
                            }
                            else -> Unit
                        }
                    }
                }
            }
            awaitOnMain(player, "playback before the seek") { it.currentTime > 0.0 && frames.get() > 0 }
            onMain {
                assertTrue("Playback had already reached the seek target", player.currentTime < SEEK_TARGET)
                assertTrue("Playback paused before the seek", !player.paused)
                player.currentTime = SEEK_TARGET
            }
            awaitOnMain(player, "the end of the numbered clip") {
                it.ended && trace.any { event -> event.type == LuxEventType.Ended }
            }
            onMain {
                assertNull(player.error)
                assertEquals(CONFORMANCE_SECONDS, player.duration, TOLERANCE_SECONDS)
                assertEquals(CONFORMANCE_SECONDS, player.currentTime, TOLERANCE_SECONDS)
                assertEquals(
                    listOf(LuxEventType.Seeking, LuxEventType.Seeked, LuxEventType.Ended),
                    trace.map { it.type },
                )
                assertEquals(SEEK_TARGET, trace[1].currentTime, TOLERANCE_SECONDS)
                assertTrue("No frames reached the surface after the seek", frames.get() > framesAtSeekCompletion)
            }
        }
    }

    private fun withVideo(
        file: String,
        width: Int,
        height: Int,
        exercise: (LuxPlayer, AtomicInteger) -> Unit,
    ) {
        val frames = AtomicInteger()
        val thread = HandlerThread("lux-frames").apply { start() }
        try {
            ImageReader.newInstance(width, height, ImageFormat.PRIVATE, IMAGES).use { reader ->
                reader.setOnImageAvailableListener(
                    { source ->
                        source.acquireLatestImage()?.use { frames.incrementAndGet() }
                    },
                    Handler(thread.looper),
                )
                LuxMediaServer(mapOf("/video.mp4" to asset(file))).use { server ->
                    val player = onMain { LuxPlayer() }
                    try {
                        onMain {
                            player.setVideoSurface(reader.surface)
                            player.source = server.url("/video.mp4")
                            player.play()
                        }
                        exercise(player, frames)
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
    fun playsAnMp4OverHttpIntoTheReplacementSurfaceToTheEnd() {
        ImageReader.newInstance(WIDTH, HEIGHT, ImageFormat.PRIVATE, IMAGES).use { previous ->
            ImageReader.newInstance(WIDTH, HEIGHT, ImageFormat.PRIVATE, IMAGES).use { replacement ->
                val thread = HandlerThread("lux-frames").apply { start() }
                try {
                    playIntoReplacementSurface(previous, replacement, Handler(thread.looper))
                } finally {
                    thread.quitSafely()
                    thread.join()
                }
            }
        }
    }

    private fun playIntoReplacementSurface(previous: ImageReader, replacement: ImageReader, handler: Handler) {
        val frameReceived = CountDownLatch(1)
        replacement.setOnImageAvailableListener(
            { source -> source.acquireLatestImage()?.use { frameReceived.countDown() } },
            handler,
        )
        LuxMediaServer(mapOf("/video.mp4" to asset("h264_high_bframes.mp4"))).use { server ->
            val finished = CountDownLatch(1)
            val player = onMain { LuxPlayer() }
            try {
                onMain {
                    player.listener = LuxPlayerListener { entry ->
                        if (entry is LuxQueueEntry.Event &&
                            (entry.event.type == LuxEventType.Ended || entry.event.type == LuxEventType.Error)
                        ) {
                            finished.countDown()
                        }
                    }
                    player.setVideoSurface(previous.surface)
                    player.setVideoSurface(replacement.surface)
                    player.source = server.url("/video.mp4")
                    player.play()
                }
                assertTrue("Playback did not finish", finished.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS))
                onMain {
                    assertNull(player.error?.message, player.error)
                    assertTrue(player.ended)
                    assertEquals(VIDEO_SECONDS, player.duration, TOLERANCE_SECONDS)
                    assertEquals(VIDEO_SECONDS, player.currentTime, TOLERANCE_SECONDS)
                }
                assertTrue(
                    "No frame reached the replacement surface",
                    frameReceived.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS),
                )
                onMain { player.setVideoSurface(null) }
                previous.acquireLatestImage().use {
                    assertNull("A frame reached the old surface", it)
                }
            } finally {
                onMain { player.close() }
            }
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
        const val CONFORMANCE_SECONDS = 10.0
        const val SEEK_TARGET = 6.0
        const val TOLERANCE_SECONDS = 0.25
        const val TIMEOUT_MILLIS = 30_000L
        const val POLL_MILLIS = 50L
    }
}
