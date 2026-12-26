package cat.lux.core

import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private class Owner : LifecycleOwner {
    val registry: LifecycleRegistry = LifecycleRegistry.createUnsafe(this)

    override val lifecycle: Lifecycle
        get() = registry

    fun move(vararg events: Lifecycle.Event) {
        events.forEach { registry.handleLifecycleEvent(it) }
    }
}

class LuxLifecycleObserverTest {
    private val fixture = Fixture()
    private val bindings = fixture.bindings
    private val player = fixture.player
    private val owner = Owner()
    private val observer = LuxLifecycleObserver(player)

    private fun start() {
        owner.registry.addObserver(observer)
        owner.move(Lifecycle.Event.ON_CREATE, Lifecycle.Event.ON_START, Lifecycle.Event.ON_RESUME)
        player.play()
        bindings.calls.clear()
    }

    @Test
    fun stoppingPauses() {
        start()

        owner.move(Lifecycle.Event.ON_PAUSE)
        assertEquals(emptyList<String>(), bindings.calls)
        owner.move(Lifecycle.Event.ON_STOP)

        assertEquals(listOf("pause"), bindings.calls)
        assertTrue(player.playbackState.value.paused)
        assertFalse(player.isClosed)
    }

    @Test
    fun theSettingKeepsPlaybackRunning() {
        start()
        player.setSetting("playback.lifecycle.pause_on_stop", "false")

        owner.move(Lifecycle.Event.ON_PAUSE, Lifecycle.Event.ON_STOP)

        assertEquals(emptyList<String>(), bindings.calls)
    }

    @Test
    fun backgroundPlaybackKeepsPlayingThroughStop() {
        start()
        player.setSetting("playback.background.enabled", "true")

        owner.move(Lifecycle.Event.ON_PAUSE, Lifecycle.Event.ON_STOP)

        assertEquals(emptyList<String>(), bindings.calls)
    }

    @Test
    fun aPauseOnAPausedPlayerIsStillCounted() {
        val before = player.pauseRequestCount

        player.pause()
        player.pause()
        player.source = "https://example.test/video.mp4"
        player.load()

        assertEquals(before + 4, player.pauseRequestCount)
    }

    @Test
    fun destroyingReleasesThePlayerAndTheObserver() {
        start()
        player.listener = LuxPlayerListener {}

        owner.move(Lifecycle.Event.ON_PAUSE, Lifecycle.Event.ON_STOP, Lifecycle.Event.ON_DESTROY)

        assertTrue(player.isClosed)
        assertEquals(1, bindings.destroyed)
        assertEquals(0, owner.registry.observerCount)
        assertNull(player.listener)
        assertTrue(fixture.scheduler.delayed.isEmpty())
    }

    @Test
    fun aLifecycleOnAnotherThreadPostsToThePlayerLooper() {
        start()
        fixture.scheduler.current = false

        owner.move(Lifecycle.Event.ON_PAUSE, Lifecycle.Event.ON_STOP, Lifecycle.Event.ON_DESTROY)
        assertEquals(emptyList<String>(), bindings.calls)
        assertEquals(0, bindings.destroyed)
        fixture.scheduler.runPosted()

        assertEquals(listOf("pause"), bindings.calls)
        assertEquals(1, bindings.destroyed)
    }

    @Test
    fun aPlayerClosedEarlierIsLeftAlone() {
        start()
        player.close()

        owner.move(Lifecycle.Event.ON_PAUSE, Lifecycle.Event.ON_STOP, Lifecycle.Event.ON_DESTROY)

        assertEquals(emptyList<String>(), bindings.calls)
        assertEquals(1, bindings.destroyed)
    }
}
