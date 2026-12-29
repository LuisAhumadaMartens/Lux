package cat.lux.port

import android.content.Context
import android.os.ParcelFileDescriptor
import android.view.accessibility.CaptioningManager
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxTextTrackMode
import cat.lux.core.LuxPlayer
import cat.lux.testing.LuxMediaServer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

private object CaptionNative {
    init {
        System.loadLibrary("lux_android_captions_test")
    }

    external fun create(probe: LuxCaptionProbe): Long

    external fun read(handle: Long): String

    external fun observed(handle: Long): String

    external fun destroy(handle: Long)
}

private const val CALLBACK_TIMEOUT_SECONDS = 10L
private const val PREPARE_TIMEOUT_MILLIS = 30_000L

private val CAPTION_SETTINGS =
    listOf(
        "accessibility_captioning_enabled",
        "accessibility_captioning_font_scale",
        "accessibility_captioning_preset",
        "accessibility_captioning_foreground_color",
        "accessibility_captioning_background_color",
        "accessibility_captioning_window_color",
        "accessibility_captioning_edge_type",
        "accessibility_captioning_typeface",
    )

@RunWith(AndroidJUnit4::class)
class LuxCaptionProbeTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context: Context = instrumentation.targetContext
    private val captioning =
        context.applicationContext.getSystemService(Context.CAPTIONING_SERVICE)
            as CaptioningManager
    private val previous = mutableMapOf<String, String>()

    private fun shell(command: String): String =
        ParcelFileDescriptor.AutoCloseInputStream(
            instrumentation.uiAutomation.executeShellCommand(command),
        ).use { it.readBytes().toString(Charsets.UTF_8).trim() }

    private fun put(name: String, value: String) {
        shell("settings put secure $name $value")
    }

    @Before
    fun saveSettings() {
        for (name in CAPTION_SETTINGS) {
            previous[name] = shell("settings get secure $name")
            shell("settings delete secure $name")
        }
    }

    @After
    fun restoreSettings() {
        for ((name, value) in previous) {
            if (value == "null" || value.isEmpty()) {
                shell("settings delete secure $name")
            } else {
                put(name, value)
            }
        }
    }

    private fun <T> withProvider(block: (Long) -> T): T {
        val handle = CaptionNative.create(LuxCaptionProbe(context))
        assertNotEquals(0L, handle)
        try {
            return block(handle)
        } finally {
            CaptionNative.destroy(handle)
        }
    }

    @Test
    fun captionsOffExpressNoPreference() {
        put("accessibility_captioning_enabled", "0")
        put("accessibility_captioning_font_scale", "1.5")
        withProvider { handle -> assertEquals("", CaptionNative.read(handle)) }
    }

    @Test
    fun theCustomStyleReachesTheProvider() {
        put("accessibility_captioning_enabled", "1")
        put("accessibility_captioning_font_scale", "1.5")
        put("accessibility_captioning_preset", "-1")
        put("accessibility_captioning_foreground_color", "-65536")
        put("accessibility_captioning_background_color", "-16776961")
        put("accessibility_captioning_window_color", "-16711936")
        put("accessibility_captioning_edge_type", "2")
        put("accessibility_captioning_typeface", "serif")
        withProvider { handle ->
            assertEquals(
                "enabled=1;scale=1.5;family=2;text=255,0,0,1;background=0,0,255,1;" +
                    "window=0,255,0,1;edge=4;",
                CaptionNative.read(handle),
            )
        }
    }

    @Test
    fun initialCaptionSelectionFollowsTheSystemOnlyWhenRequested() {
        val assets = instrumentation.context.assets
        val files =
            listOf(
                "master.m3u8", "english.m3u8", "english.m4s", "spanish.m3u8",
                "spanish.m4s", "video.m3u8", "video.m4s", "captions.m3u8", "captions.vtt",
            ).associate { name -> "/$name" to assets.open(name).use { it.readBytes() } }

        LuxMediaServer(files).use { server ->
            fun initialMode(follow: Boolean): LuxTextTrackMode =
                runBlocking {
                    withTimeout(PREPARE_TIMEOUT_MILLIS) {
                        withContext(Dispatchers.Main) {
                            LuxPlayer().use { player ->
                                player.setAppSetting("text.follow_system_preference", follow.toString())
                                player.setAppSetting("text.auto_select", "preferred_language")
                                player.setSetting("tracks.audio.preferred_languages", "en")
                                player.prepare(server.url("/master.m3u8"))
                                player.textTracks.single().mode
                            }
                        }
                    }
                }

            put("accessibility_captioning_enabled", "1")
            assertEquals(LuxTextTrackMode.Disabled, initialMode(follow = false))
            assertEquals(LuxTextTrackMode.Showing, initialMode(follow = true))
            put("accessibility_captioning_enabled", "0")
            assertEquals(LuxTextTrackMode.Disabled, initialMode(follow = true))
        }
    }

    @Test
    fun turningCaptionsOnNotifiesTheObserver() {
        val changed = CountDownLatch(1)
        val listener =
            object : CaptioningManager.CaptioningChangeListener() {
                override fun onEnabledChanged(enabled: Boolean) {
                    if (enabled) {
                        changed.countDown()
                    }
                }
            }
        withProvider { handle ->
            captioning.addCaptioningChangeListener(listener)
            try {
                put("accessibility_captioning_enabled", "1")
                assertTrue(changed.await(CALLBACK_TIMEOUT_SECONDS, TimeUnit.SECONDS))
                instrumentation.waitForIdleSync()
                assertTrue(CaptionNative.observed(handle).startsWith("enabled=1;"))
            } finally {
                captioning.removeCaptioningChangeListener(listener)
            }
        }
    }
}
