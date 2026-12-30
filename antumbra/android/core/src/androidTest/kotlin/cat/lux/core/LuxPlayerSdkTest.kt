package cat.lux.core

import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxEventType
import cat.lux.settings.LuxSettings
import cat.lux.testing.LuxMediaServer
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.async
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxPlayerSdkTest {
    private class Owner : LifecycleOwner {
        val registry = LifecycleRegistry(this)

        override val lifecycle: Lifecycle
            get() = registry
    }

    private fun <T> onMain(block: () -> T): T {
        var outcome: Result<T>? = null
        InstrumentationRegistry.getInstrumentation().runOnMainSync { outcome = runCatching(block) }
        return outcome!!.getOrThrow()
    }

    @Test
    fun everyTypedSettingDecodesTheNativeValue() {
        onMain {
            LuxPlayer().use { player ->
                assertTrue(LuxSettings.all.isNotEmpty())
                LuxSettings.all.forEach { player.getSetting(it) }
                assertTrue(player.getSetting(LuxSettings.PLAYBACK_LIFECYCLE_PAUSE_ON_STOP))
                player.setSetting(LuxSettings.PLAYBACK_LIFECYCLE_PAUSE_ON_STOP, false)
                assertFalse(player.getSetting(LuxSettings.PLAYBACK_LIFECYCLE_PAUSE_ON_STOP))
            }
        }
    }

    @Test
    fun nativeLogAndTraceRecordsReachTheSinks() {
        val logs = mutableListOf<LuxLogRecord>()
        val traces = mutableListOf<LuxTraceRecord>()
        val player = onMain { LuxPlayer(logSink = { logs.add(it) }, traceSink = { traces.add(it) }) }
        try {
            onMain {
                player.setSetting(LuxSettings.OBSERVABILITY_TRACE_CATEGORIES, listOf("player"))
                player.pause()
            }
            onMain {
                val log = logs.single { it.message == "pause requested" }
                assertEquals(LuxDiagnosticCategory.PLAYER, log.category)
                assertEquals(LuxLogLevel.INFO, log.level)
                val trace = traces.single { it.name == "player.pause" }
                assertEquals(LuxDiagnosticCategory.PLAYER, trace.category)
                assertEquals(LuxTracePhase.INSTANT, trace.phase)
            }
        } finally {
            onMain { player.close() }
        }
    }

    @Test
    fun prepareReportsTheNativeLoadFailureAndUpdatesTheState() {
        LuxMediaServer(emptyMap()).use { server ->
            val source = server.url("/missing.mp4")
            val player = onMain { LuxPlayer() }
            try {
                val failure =
                    runBlocking {
                        withTimeout(TIMEOUT_MILLIS) {
                            runCatching { player.prepare(source) }.exceptionOrNull()
                        }
                    }
                assertTrue("Unexpected outcome: $failure", failure is LuxPlaybackException)
                val state =
                    runBlocking { withTimeout(TIMEOUT_MILLIS) { player.playbackState.first { it.error != null } } }
                assertEquals(source, state.source)
                assertNotNull(state.error)
            } finally {
                onMain { player.close() }
            }
        }
    }

    @Test
    fun eventsReachTheSharedFlow() {
        val player = onMain { LuxPlayer() }
        try {
            val first =
                runBlocking {
                    withTimeout(TIMEOUT_MILLIS) {
                        val awaited =
                            async(start = CoroutineStart.UNDISPATCHED) {
                                player.events.first { it.event.type == LuxEventType.LoadStart }
                            }
                        onMain {
                            player.source = "https://example.test/video.mp4"
                            player.load()
                        }
                        awaited.await()
                    }
                }
            assertEquals(LuxEventType.LoadStart, first.event.type)
        } finally {
            onMain { player.close() }
        }
    }

    @Test
    fun theLifecyclePausesAndReleasesTheNativePlayer() {
        val before = LuxNative.diagnostics()
        onMain {
            val owner = Owner()
            val player = LuxPlayer()
            owner.registry.addObserver(LuxLifecycleObserver(player))
            owner.registry.handleLifecycleEvent(Lifecycle.Event.ON_CREATE)
            owner.registry.handleLifecycleEvent(Lifecycle.Event.ON_START)
            player.play()
            assertFalse(player.paused)
            owner.registry.handleLifecycleEvent(Lifecycle.Event.ON_STOP)
            assertTrue(player.paused)
            owner.registry.handleLifecycleEvent(Lifecycle.Event.ON_DESTROY)
            assertTrue(player.isClosed)
        }
        assertArrayEquals(before, LuxNative.diagnostics())
    }

    private companion object {
        const val TIMEOUT_MILLIS = 10_000L
    }
}
