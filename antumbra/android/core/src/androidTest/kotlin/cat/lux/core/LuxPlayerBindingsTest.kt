package cat.lux.core

import android.graphics.ImageFormat
import android.media.ImageReader
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.ErrorCode
import cat.lux.LuxEventType
import cat.lux.LuxStatus
import java.util.Collections
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxPlayerBindingsTest {
    private fun <T> onMain(block: () -> T): T {
        var outcome: Result<T>? = null
        InstrumentationRegistry.getInstrumentation().runOnMainSync { outcome = runCatching(block) }
        return outcome!!.getOrThrow()
    }

    private fun expectStatus(status: LuxStatus, block: () -> Unit) {
        try {
            block()
        } catch (exception: LuxException) {
            assertEquals(status, exception.status)
            return
        }
        fail("Expected LuxException with $status")
    }

    @Test
    fun apiVersionIsNegotiated() {
        val version = Lux.apiVersion()
        assertTrue(version > 0)
        assertTrue(Lux.supportsApiVersion(version))
        assertFalse(Lux.supportsApiVersion(version + 1))
    }

    @Test
    fun statusCodesMatchTheGeneratedEnumeration() {
        assertArrayEquals(
            LuxStatus.entries.map { it.value }.toIntArray(),
            LuxNative.statusCodes(),
        )
    }

    @Test
    fun everyCatalogueErrorCodeMatchesTheNativeCode() {
        val native = LuxNative.errorCodes()
        val generated = ErrorCode.entries.map { it.code }
        assertEquals(generated.size, native.size)
        assertEquals(generated.toSet(), native.toSet())
        for (code in native) {
            assertEquals(code, LuxPlayerError(0, "LUX-$code").detail?.code)
        }
    }

    @Test
    fun propertiesRoundTrip() {
        onMain {
            LuxPlayer().use { player: LuxPlayer ->
                assertEquals(0, player.networkState)
                player.autoplay = true
                assertTrue(player.autoplay)
                player.loop = true
                assertTrue(player.loop)
                player.muted = true
                assertTrue(player.muted)
                player.preservesPitch = false
                assertFalse(player.preservesPitch)
                player.volume = 0.25
                assertEquals(0.25, player.volume, 0.0)
                player.playbackRate = 1.5
                assertEquals(1.5, player.playbackRate, 0.0)
                player.defaultPlaybackRate = 0.5
                assertEquals(0.5, player.defaultPlaybackRate, 0.0)
                player.preload = LuxPreload.Metadata
                assertEquals(LuxPreload.Metadata, player.preload)
                assertNull(player.error)
                player.source = "https://example.test/video.mp4"
                assertEquals("https://example.test/video.mp4", player.source)
                assertTrue(player.paused)
                assertFalse(player.ended)
                assertTrue(player.buffered.isEmpty())
                assertNull(player.error)
                assertNull(player.startDateMillis)
                assertNull(player.liveLatency)
                assertNotNull(player.statistics)
            }
        }
    }

    @Test
    fun canPlayTypeRecognisesAacInMp4AndRejectsUnknownTypes() {
        onMain {
            LuxPlayer().use { player: LuxPlayer ->
                assertEquals(LuxCanPlayType.Probably, player.canPlayType("audio/mp4; codecs=\"mp4a.40.2\""))
                assertEquals(LuxCanPlayType.None, player.canPlayType("video/x-lux-unknown"))
            }
        }
    }

    @Test
    fun nonAsciiSourcesCrossTheBoundaryAsUtf8() {
        onMain {
            LuxPlayer().use { player ->
                player.source = "https://example.test/ü/中.mp4"
                assertTrue(player.source.startsWith("https://example.test/"))
                assertTrue(player.source.endsWith(".mp4"))
                assertFalse(player.source.contains('\uFFFD'))
            }
        }
    }

    @Test
    fun settingsRoundTripAndRejectInvalidValues() {
        onMain {
            LuxPlayer().use { player: LuxPlayer ->
                val key = "player.events.timeupdate_interval_ms"
                assertEquals("250", player.getSetting(key))
                player.setSetting(key, "100")
                assertEquals("100", player.getSetting(key))
                expectStatus(LuxStatus.InvalidArgument) { player.setSetting(key, "invalid") }
                expectStatus(LuxStatus.InvalidArgument) { player.getSetting("no.such.key") }
                player.resetUserSetting(key)
                assertEquals("250", player.getSetting(key))
            }
        }
    }

    @Test
    fun linearAdCallsCrossTheBoundary() {
        onMain {
            LuxPlayer().use { player ->
                assertNull(player.linearAd)
                assertNull(player.preparedLinearAd)
                assertFalse(player.prepareLinearAd(""))
                assertFalse(player.startLinearAd(""))
                assertTrue(player.prepareLinearAd("https://example.test/ü/中.mp4"))
                val prepared = player.preparedLinearAd
                assertNotNull(prepared)
                assertEquals(0.0, prepared!!.position, 0.0)
                assertTrue(prepared.paused)
                assertFalse(prepared.complete)
                player.discardPreparedLinearAd()
                assertNull(player.preparedLinearAd)
                player.setLinearAdPaused(true)
                player.setLinearAdBreakTime(1.5)
                expectStatus(LuxStatus.InvalidArgument) { player.setLinearAdBreakTime(-1.0) }
                player.endLinearAd()
                assertNull(player.linearAd)
            }
        }
    }

    @Test
    fun nativeStatusesBecomeExceptions() {
        val handle = onMain { LuxNative.create({}, false, null, null) }
        expectStatus(LuxStatus.WrongThread) { LuxNative.getVolume(handle) }
        onMain {
            expectStatus(LuxStatus.InvalidArgument) { LuxNative.timeRange(handle, 0, 5) }
            LuxNative.destroy(handle)
            expectStatus(LuxStatus.InvalidHandle) { LuxNative.getVolume(handle) }
            expectStatus(LuxStatus.InvalidHandle) { LuxNative.destroy(handle) }
        }
    }

    @Test
    fun videoSurfaceBindingRejectsWrongThreadAndDestroyedHandle() {
        ImageReader.newInstance(16, 16, ImageFormat.PRIVATE, 2).use { reader ->
            val surface = reader.surface
            val handle = onMain { LuxNative.create({}, false, null, null) }
            try {
                expectStatus(LuxStatus.WrongThread) { LuxNative.setVideoSurface(handle, surface) }
            } finally {
                onMain { LuxNative.destroy(handle) }
            }
            onMain {
                expectStatus(LuxStatus.InvalidHandle) { LuxNative.setVideoSurface(handle, surface) }
                assertTrue(surface.isValid)
            }
        }
    }

    @Test
    fun closedPlayersRejectUse() {
        onMain {
            val player = LuxPlayer()
            player.close()
            player.close()
            assertTrue(player.isClosed)
            try {
                player.volume
                fail("Expected IllegalStateException")
            } catch (expected: IllegalStateException) {
                assertNotNull(expected.message)
            }
        }
    }

    @Test
    fun creatingAndClosingManyPlayersLeavesNothingBehind() {
        val before = LuxNative.diagnostics()
        onMain {
            repeat(200) {
                LuxPlayer().use { player ->
                    player.listener = LuxPlayerListener {}
                    player.volume = 0.5
                }
            }
        }
        assertArrayEquals(before, LuxNative.diagnostics())
    }

    @Test
    fun loadingASourceDeliversEventsOnTheMainThread() {
        val received = Collections.synchronizedList(mutableListOf<LuxEventType>())
        val loadStarted = CountDownLatch(1)
        val onMainThread = BooleanArray(1) { true }
        val player: LuxPlayer = onMain {
            LuxPlayer().also {
                it.listener = LuxPlayerListener { entry ->
                    if (entry is LuxQueueEntry.Event) {
                        received.add(entry.event.type)
                        if (android.os.Looper.myLooper() !== android.os.Looper.getMainLooper()) {
                            onMainThread[0] = false
                        }
                        if (entry.event.type == LuxEventType.LoadStart) {
                            loadStarted.countDown()
                        }
                    }
                }
            }
        }
        try {
            onMain {
                player.source = "https://example.test/video.mp4"
                player.load()
            }
            assertTrue("Events received: $received", loadStarted.await(10, TimeUnit.SECONDS))
            assertTrue(onMainThread[0])
        } finally {
            onMain { player.close() }
        }
    }
}
