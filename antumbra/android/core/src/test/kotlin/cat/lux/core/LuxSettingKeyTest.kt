package cat.lux.core

import cat.lux.settings.LuxSettings
import cat.lux.settings.PlaybackVideoSurfaceType
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class LuxSettingKeyTest {
    private val fixture = Fixture()
    private val bindings = fixture.bindings
    private val player = fixture.player

    @Test
    fun typedValuesCrossAsTheSchemaText() {
        player.setSetting(LuxSettings.PLAYBACK_RATE_MAX, 3.5)
        player.setSetting(LuxSettings.PLAYBACK_LIFECYCLE_PAUSE_ON_STOP, false)
        player.setSetting(LuxSettings.PLAYBACK_VIDEO_SURFACE_TYPE, PlaybackVideoSurfaceType.TextureView)

        assertEquals("3.5", bindings.settings["playback.rate.max"])
        assertEquals("false", bindings.settings["playback.lifecycle.pause_on_stop"])
        assertEquals("texture_view", bindings.settings["playback.video.surface_type"])
        assertEquals(3.5, player.getSetting(LuxSettings.PLAYBACK_RATE_MAX), 0.0)
        assertEquals(
            PlaybackVideoSurfaceType.TextureView,
            player.getSetting(LuxSettings.PLAYBACK_VIDEO_SURFACE_TYPE),
        )
    }

    @Test
    fun theAppLayerAndTheResetUseTheKeyName() {
        player.setAppSetting(LuxSettings.PLAYBACK_LIFECYCLE_PAUSE_ON_STOP, false)
        player.resetUserSetting(LuxSettings.PLAYBACK_LIFECYCLE_PAUSE_ON_STOP)

        assertEquals(
            listOf(
                "setApp playback.lifecycle.pause_on_stop=false",
                "reset playback.lifecycle.pause_on_stop",
            ),
            bindings.calls,
        )
    }

    @Test
    fun listsUseCommasAndRejectAmbiguousElements() {
        val key = stringListSetting("test.list")

        assertEquals(listOf("a", "b"), key.decode("a,b"))
        assertEquals(emptyList<String>(), key.decode(""))
        assertEquals("a,b", key.encode(listOf("a", "b")))
        assertThrows(IllegalArgumentException::class.java) { key.encode(listOf("a,b")) }
        assertThrows(IllegalArgumentException::class.java) { key.encode(listOf("")) }
    }

    @Test
    fun anUnexpectedValueNamesTheSetting() {
        bindings.settings["playback.rate.max"] = "fast"

        val failure = assertThrows(IllegalStateException::class.java) {
            player.getSetting(LuxSettings.PLAYBACK_RATE_MAX)
        }

        assertTrue(failure.message.orEmpty().contains("playback.rate.max"))
    }

    @Test
    fun everyGeneratedKeyHasADistinctName() {
        val names = LuxSettings.all.map { it.name }

        assertEquals(names.size, names.toSet().size)
        assertTrue("playback.lifecycle.pause_on_stop" in names)
    }
}
