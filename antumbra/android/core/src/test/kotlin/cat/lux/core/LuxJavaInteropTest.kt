package cat.lux.core

import cat.lux.LuxEventType
import org.junit.Assert.assertEquals
import org.junit.Test

class LuxJavaInteropTest {
    @Test
    fun aJavaCallerDrivesThePlayer() {
        val fixture = Fixture()
        val seen = JavaSample.start(fixture.player, "https://example.test/a.mp4")
        fixture.bindings.emit(LuxEventType.Playing)

        fixture.player.drain()

        assertEquals(listOf(LuxEventType.LoadStart, LuxEventType.Playing), seen)
        assertEquals("https://example.test/a.mp4", fixture.bindings.source)
        assertEquals("false", fixture.bindings.settings["playback.lifecycle.pause_on_stop"])
        assertEquals(listOf("setSource", "load", "play"), fixture.bindings.calls)
    }
}
