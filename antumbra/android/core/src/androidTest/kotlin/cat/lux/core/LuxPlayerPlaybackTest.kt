package cat.lux.core

import android.graphics.ImageFormat
import android.media.ImageReader
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Assume.assumeTrue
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
    fun resumesHlsPlaybackAfterTheDefaultNetworkChanges() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        val connectivity = checkNotNull(instrumentation.targetContext.getSystemService(ConnectivityManager::class.java))
        val original = connectivity.activeNetwork
        val capabilities = original?.let(connectivity::getNetworkCapabilities)
        val radio = when {
            capabilities?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) == true -> "wifi"
            capabilities?.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) == true -> "data"
            else -> null
        }
        assumeTrue("The device needs a default Wi-Fi or mobile network", radio != null)
        val segments = listOf(HLS_PLAYLIST, "/hls-fmp4-init.mp4", "/hls-fmp4-0.m4s", HLS_LAST_SEGMENT)
        LuxMediaServer(segments.associateWith { asset(it.removePrefix("/")) }, HLS_LAST_SEGMENT).use { server ->
            ImageReader.newInstance(WIDTH, HLS_HEIGHT, ImageFormat.PRIVATE, IMAGES).use { reader ->
                reader.setOnImageAvailableListener(
                    { source -> source.acquireLatestImage()?.close() },
                    Handler(Looper.getMainLooper()),
                )
                val player = onMain { LuxPlayer() }
                try {
                    val generation = onMain {
                        player.setVideoSurface(reader.surface)
                        player.setSetting("buffer.start_threshold_ms", "250")
                        player.setSetting("network.http.read_timeout_ms", "120000")
                        player.source = server.url(HLS_PLAYLIST)
                        player.play()
                        player.loadGeneration
                    }
                    assertTrue("The second media segment was never requested", server.awaitStalledResponse(TIMEOUT_MILLIS))
                    awaitPlayback(player) { _, timeline -> timeline.currentTime > 0.15 }
                    assertEquals(1, server.stalledPathGetCount)

                    replaceDefaultNetwork(connectivity, checkNotNull(original), checkNotNull(radio))

                    awaitPlayback(player) { state, _ -> state.ended }
                    assertTrue("Lux never requested the stalled segment again", server.stalledPathGetCount > 1)
                    onMain {
                        assertEquals(generation, player.loadGeneration)
                        assertEquals(VIDEO_SECONDS, player.currentTime, TOLERANCE_SECONDS)
                    }
                } finally {
                    onMain {
                        reader.setOnImageAvailableListener(null, null)
                        player.close()
                    }
                }
            }
        }
    }

    private fun awaitPlayback(player: LuxPlayer, reached: (LuxPlaybackState, LuxTimeline) -> Boolean) {
        val state = runBlocking {
            withTimeout(TIMEOUT_MILLIS) {
                player.playbackState.combine(player.timeline) { state, timeline -> state to timeline }
                    .first { (state, timeline) -> state.error != null || reached(state, timeline) }
                    .first
            }
        }
        assertNull("Playback failed: ${state.error?.detail}", state.error)
    }

    private fun replaceDefaultNetwork(connectivity: ConnectivityManager, original: Network, radio: String) {
        val departed = CountDownLatch(1)
        val replacement = CountDownLatch(1)
        val callback = object : ConnectivityManager.NetworkCallback() {
            override fun onLost(network: Network) {
                if (network == original) {
                    departed.countDown()
                }
            }

            override fun onAvailable(network: Network) {
                if (network != original) {
                    departed.countDown()
                    replacement.countDown()
                }
            }
        }
        assertEquals(original, connectivity.activeNetwork)
        connectivity.registerDefaultNetworkCallback(callback)
        try {
            try {
                shell("svc $radio disable")
                assertTrue("The original network stayed available", departed.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS))
            } finally {
                shell("svc $radio enable")
            }
            assertTrue("No replacement default network appeared", replacement.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS))
        } finally {
            connectivity.unregisterNetworkCallback(callback)
        }
    }

    private fun shell(command: String) {
        val output = InstrumentationRegistry.getInstrumentation().uiAutomation.executeShellCommand(command)
        ParcelFileDescriptor.AutoCloseInputStream(output).use { it.readBytes() }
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
        const val HLS_HEIGHT = 90
        const val HLS_PLAYLIST = "/hls-fmp4.m3u8"
        const val HLS_LAST_SEGMENT = "/hls-fmp4-1.m4s"
        const val IMAGES = 4
        const val VIDEO_SECONDS = 2.0
        const val TOLERANCE_SECONDS = 0.25
        const val TIMEOUT_MILLIS = 30_000L
        const val POLL_MILLIS = 50L
    }
}
