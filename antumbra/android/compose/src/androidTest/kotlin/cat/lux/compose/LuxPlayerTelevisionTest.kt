package cat.lux.compose

import android.view.KeyEvent
import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.ComposeTimeoutException
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxTextTrackKind
import cat.lux.LuxTextTrackMode
import cat.lux.LuxUiAdEvent
import cat.lux.LuxUiAdFlag
import cat.lux.LuxUiEffect
import cat.lux.LuxUiIntent
import cat.lux.LuxUiLayout
import cat.lux.LuxUiPresentation
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiEffectListener
import cat.lux.core.LuxUiHostEffect
import cat.lux.core.LuxUiProviderAdEvent
import cat.lux.settings.LuxSettings
import cat.lux.testing.LuxMediaServer
import kotlin.math.abs
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

private const val CUSTOM = "bookmark"
private const val TIMEOUT_MILLIS = 10_000L
private const val ROW_PRESSES = 8
private const val SEEK_TOLERANCE_SECONDS = 0.15
private const val LIVE_PERIODS = 20
private const val BEHIND_LIVE_SECONDS = 5.0
private const val LIVE_EDGE_FRACTION = 0.7

private val SPEEDS = listOf(0.5, 1.0, 1.25, 1.5, 2.0)
private val LIVE_SEGMENTS = listOf("dash-init-1.mp4", "dash-1-1.m4s", "dash-1-2.m4s")

private val ROW =
    List(ROW_PRESSES) { KeyEvent.KEYCODE_DPAD_LEFT } + List(ROW_PRESSES) { KeyEvent.KEYCODE_DPAD_RIGHT }

private val SWEEP =
    ROW + KeyEvent.KEYCODE_DPAD_DOWN + ROW + KeyEvent.KEYCODE_DPAD_UP + KeyEvent.KEYCODE_DPAD_UP + ROW

@RunWith(AndroidJUnit4::class)
class LuxPlayerTelevisionTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val effects = mutableListOf<LuxUiHostEffect>()
    private var leftToTheApp = 0
    private lateinit var player: LuxPlayer
    private lateinit var ui: LuxUi

    @Before
    fun showThePlayer() {
        instrumentation.setInTouchMode(false)
        compose.runOnUiThread {
            player = LuxPlayer(headless = true)
            ui = LuxUi(player, LuxUiLayout.Tv)
            ui.listener = LuxUiEffectListener { effects.add(it) }
            ui.registerControl(CUSTOM)
            ui.send(LuxUiIntent.ShowControls)
            compose.activity.onBackPressedDispatcher.addCallback(
                object : OnBackPressedCallback(true) {
                    override fun handleOnBackPressed() {
                        leftToTheApp += 1
                    }
                },
            )
        }
        compose.setContent { LuxPlayerView(ui, Modifier.fillMaxSize()) }
        compose.waitUntil(TIMEOUT_MILLIS) { compose.activity.hasWindowFocus() }
        compose.waitForIdle()
    }

    @After
    fun closeThePlayer() {
        compose.runOnUiThread {
            ui.close()
            player.close()
        }
    }

    @Test
    fun everyControlIsReachedAndActivatedWithTheDirectionalPad() {
        press(KeyEvent.KEYCODE_DPAD_RIGHT)
        val controls = ui.controls.value.items.filter { it.visible && it.focusable }.map { it.name }
        assertTrue("$controls", controls.containsAll(listOf("mute", "volume", "settings", "fullscreen", CUSTOM)))
        for (name in controls) {
            focusOn(name)
        }

        focusOn("volume")
        val loud = volume()
        press(KeyEvent.KEYCODE_DPAD_DOWN)
        compose.waitUntil(TIMEOUT_MILLIS) { volume() < loud }

        focusOn("mute")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.controls.value["mute"]?.pressed == true }

        focusOn(CUSTOM)
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { effects.any { it.kind == LuxUiEffect.CustomAction } }

        focusOn("fullscreen")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { effects.any { it.kind == LuxUiEffect.RequestPresentation } }

        focusOn("settings")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.open }
        compose.onNodeWithTag("player").assertIsFocused()
    }

    @Test
    fun directionalPadSeeksAndTogglesPlaybackWithLoadedMedia() = withLoadedMedia {
        compose.waitUntil(TIMEOUT_MILLIS) { ui.focus.value.target == "play_pause" }

        press(KeyEvent.KEYCODE_DPAD_UP)
        assertEquals("seek_bar", ui.focus.value.target)
        press(KeyEvent.KEYCODE_DPAD_RIGHT)
        awaitPosition(1.0)
        press(KeyEvent.KEYCODE_DPAD_LEFT)
        awaitPosition(0.0)

        press(KeyEvent.KEYCODE_DPAD_DOWN)
        focusOn("play_pause")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        awaitPaused(false)
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        awaitPaused(true)

        compose.runOnUiThread { ui.reportPresentationAvailable(LuxUiPresentation.PictureInPicture, true) }
        compose.waitUntil(TIMEOUT_MILLIS) { ui.controls.value["pip"]?.focusable == true }
        focusOn("pip")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) {
            effects.any {
                it.kind == LuxUiEffect.RequestPresentation && it.presentation == LuxUiPresentation.PictureInPicture
            }
        }
    }

    @Test
    fun everySettingsMenuEntryIsChosenWithTheDirectionalPad() {
        compose.runOnUiThread { player.addTextTrack(LuxTextTrackKind.Subtitles, "English", "en") }
        press(KeyEvent.KEYCODE_DPAD_RIGHT)
        compose.waitUntil(TIMEOUT_MILLIS) {
            ui.menu.value.root?.children?.map { it.labelKey } == listOf("menu.subtitles", "menu.speed")
        }
        val (captions, speed) = requireNotNull(ui.menu.value.root).children
        assertEquals(2, captions.children.size)
        assertEquals(SPEEDS.size, speed.children.size)

        chooseFromTheMenu(0, 1)
        compose.waitUntil(TIMEOUT_MILLIS) { captionMode() == LuxTextTrackMode.Showing }
        chooseFromTheMenu(0, 0)
        compose.waitUntil(TIMEOUT_MILLIS) { captionMode() != LuxTextTrackMode.Showing }

        for ((index, rate) in SPEEDS.withIndex()) {
            chooseFromTheMenu(1, index)
            compose.waitUntil(TIMEOUT_MILLIS) { compose.runOnUiThread { player.playbackRate } == rate }
        }

        openMenu()
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.path == listOf(0) }
        press(KeyEvent.KEYCODE_DPAD_LEFT)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.path.isEmpty() }
        assertTrue(ui.menu.value.open)
        press(KeyEvent.KEYCODE_BACK)
        compose.waitUntil(TIMEOUT_MILLIS) { !ui.menu.value.open }
    }

    @Test
    fun everyControlOfASkippableAdBreakIsActivatedWithTheDirectionalPad() {
        press(KeyEvent.KEYCODE_DPAD_RIGHT)
        val skippable = setOf(LuxUiAdFlag.Skippable)
        compose.runOnUiThread {
            ui.reportAdEvent(LuxUiProviderAdEvent(LuxUiAdEvent.BreakStart))
            ui.reportAdEvent(
                LuxUiProviderAdEvent(
                    type = LuxUiAdEvent.AdStart,
                    flags = skippable + LuxUiAdFlag.ClickThrough,
                    positionSeconds = 0.0,
                    skipOffsetSeconds = 0.0,
                ),
            )
            ui.reportAdEvent(LuxUiProviderAdEvent(LuxUiAdEvent.SkippableStateChange, skippable))
        }
        compose.waitUntil(TIMEOUT_MILLIS) { ui.controls.value["skip_ad"]?.focusable == true }
        val controls = ui.controls.value.items.filter { it.visible && it.focusable }.map { it.name }
        assertEquals(
            setOf("play_pause", "mute", "volume", "fullscreen", "skip_ad", "ad_learn_more"),
            controls.toSet(),
        )

        focusOn("volume")
        val loud = volume()
        press(KeyEvent.KEYCODE_DPAD_DOWN)
        compose.waitUntil(TIMEOUT_MILLIS) { volume() < loud }

        focusOn("mute")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.controls.value["mute"]?.pressed == true }

        focusOn("fullscreen")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { effects.any { it.kind == LuxUiEffect.RequestPresentation } }

        focusOn("play_pause")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { effects.any { it.kind == LuxUiEffect.AdPause } }

        focusOn("ad_learn_more")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { effects.any { it.kind == LuxUiEffect.AdClickThrough } }

        focusOn("skip_ad")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { effects.any { it.kind == LuxUiEffect.SkipAd } }

        compose.runOnUiThread { ui.reportAdEvent(LuxUiProviderAdEvent(LuxUiAdEvent.BreakEnd)) }
        compose.waitUntil(TIMEOUT_MILLIS) { ui.controls.value["settings"]?.focusable == true }
        assertFalse(ui.modes.value.ad.active)
        focusOn("settings")
    }

    @Test
    fun theLiveControlReturnsToTheLiveEdgeWithTheDirectionalPad() {
        val files =
            LIVE_SEGMENTS.associate { name ->
                "/$name" to instrumentation.context.assets.open(name).use { it.readBytes() }
            } + ("/live.m3u8" to livePlaylist())
        LuxMediaServer(files).use { server ->
            compose.runOnUiThread {
                player.setSetting(LuxSettings.UI_THEME_OPTIONS, listOf("controls=always"))
                player.setSetting(LuxSettings.UI_CONTROLS_SEEK_STEP_MS, 10_000L)
                player.setSetting(LuxSettings.LIVE_TARGET_LATENCY_MS, 5_000L)
                player.setSetting(LuxSettings.LIVE_SEEK_TO_LIVE_THRESHOLD_MS, 1_000L)
                player.source = server.url("/live.m3u8")
                player.load()
                ui.send(LuxUiIntent.ShowControls)
            }
            awaitLive {
                liveLabel() == "control.live" &&
                    seekBarPosition() > LIVE_EDGE_FRACTION &&
                    ui.controls.value["seek_bar"]?.focusable == true &&
                    ui.focus.value.target == "play_pause"
            }
            val edge = player.timeline.value.currentTime

            press(KeyEvent.KEYCODE_DPAD_UP)
            assertEquals("seek_bar", ui.focus.value.target)
            press(KeyEvent.KEYCODE_DPAD_LEFT)
            awaitLive {
                liveLabel() == "control.go_live" &&
                    player.timeline.value.currentTime < edge - BEHIND_LIVE_SECONDS
            }

            press(KeyEvent.KEYCODE_DPAD_DOWN)
            focusOn("live")
            press(KeyEvent.KEYCODE_DPAD_CENTER)
            awaitLive {
                liveLabel() == "control.live" &&
                    player.timeline.value.currentTime > edge - BEHIND_LIVE_SECONDS
            }
        }
    }

    @Test
    fun mediaKeysSeekAndTogglePlaybackStartingWithTheOverlayHidden() = withLoadedMedia {
        compose.runOnUiThread {
            player.setSetting(LuxSettings.UI_THEME_OPTIONS, listOf("controls=theme"))
        }

        pressMediaKeyWithHiddenControls(KeyEvent.KEYCODE_MEDIA_FAST_FORWARD)
        awaitPosition(2.0)
        pressMediaKeyWithHiddenControls(KeyEvent.KEYCODE_MEDIA_REWIND)
        awaitPosition(0.0)

        pressMediaKeyWithHiddenControls(KeyEvent.KEYCODE_MEDIA_PLAY)
        awaitPaused(false)
        pressMediaKeyWithHiddenControls(KeyEvent.KEYCODE_MEDIA_PAUSE)
        awaitPaused(true)
        pressMediaKeyWithHiddenControls(KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE)
        awaitPaused(false)
    }

    @Test
    fun backClosesTheMenuThenHidesTheControlsThenReachesTheApp() {
        press(KeyEvent.KEYCODE_DPAD_RIGHT)
        focusOn("settings")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.open }

        press(KeyEvent.KEYCODE_BACK)
        compose.waitUntil(TIMEOUT_MILLIS) { !ui.menu.value.open }
        assertTrue(ui.modes.value.chromeVisible)

        press(KeyEvent.KEYCODE_BACK)
        compose.waitUntil(TIMEOUT_MILLIS) { !ui.modes.value.chromeVisible }
        compose.runOnIdle { assertEquals(0, leftToTheApp) }

        press(KeyEvent.KEYCODE_BACK)
        compose.runOnIdle { assertEquals(1, leftToTheApp) }
    }

    @Test
    fun aKeyShowsTheControlsAgainOnTheLastControl() {
        press(KeyEvent.KEYCODE_DPAD_RIGHT)
        assertNotNull(ui.focus.value.target)
        focusOn("fullscreen")

        for (key in listOf(KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_DPAD_LEFT)) {
            press(KeyEvent.KEYCODE_BACK)
            compose.waitUntil(TIMEOUT_MILLIS) { !ui.modes.value.chromeVisible }
            assertNull(ui.focus.value.target)

            press(key)

            compose.waitUntil(TIMEOUT_MILLIS) { ui.modes.value.chromeVisible }
            assertEquals("fullscreen", ui.focus.value.target)
        }
        compose.runOnIdle { assertTrue("$effects", effects.isEmpty()) }
        compose.onNodeWithTag("player").assertIsFocused()
    }

    private fun press(key: Int) {
        instrumentation.sendKeyDownUpSync(key)
        compose.waitForIdle()
    }

    private fun withLoadedMedia(test: () -> Unit) {
        val audio = instrumentation.context.assets.open("audio-aac.mp4").use { it.readBytes() }
        val path = "/audio.mp4"
        LuxMediaServer(mapOf(path to audio)).use { server ->
            compose.runOnUiThread {
                player.setSetting(LuxSettings.UI_THEME_OPTIONS, listOf("controls=always"))
                player.setSetting(LuxSettings.UI_CONTROLS_SEEK_STEP_MS, 1_000L)
                player.loop = true
                player.source = server.url(path)
                player.load()
                ui.send(LuxUiIntent.ShowControls)
            }
            compose.waitUntil(TIMEOUT_MILLIS) {
                assertNull(player.playbackState.value.error)
                ui.controls.value["seek_bar"]?.focusable == true &&
                    ui.controls.value["play_pause"]?.focusable == true
            }
            try {
                test()
            } finally {
                compose.runOnUiThread { player.pause() }
            }
        }
    }

    private fun pressMediaKeyWithHiddenControls(key: Int) {
        if (ui.modes.value.chromeVisible) {
            press(KeyEvent.KEYCODE_BACK)
        }
        compose.waitUntil(TIMEOUT_MILLIS) { !ui.modes.value.chromeVisible }
        assertNull(ui.focus.value.target)
        press(key)
    }

    private fun awaitPosition(expected: Double) {
        compose.waitUntil(TIMEOUT_MILLIS) {
            val state = player.playbackState.value
            assertNull(state.error)
            state.paused && !state.seeking && abs(player.timeline.value.currentTime - expected) < SEEK_TOLERANCE_SECONDS
        }
    }

    private fun awaitPaused(paused: Boolean) {
        compose.waitUntil(TIMEOUT_MILLIS) {
            val state = player.playbackState.value
            assertNull(state.error)
            state.paused == paused && !state.ended
        }
    }

    private fun focusOn(name: String) {
        for (key in SWEEP) {
            if (ui.focus.value.target == name) {
                return
            }
            press(key)
        }
        assertEquals(name, ui.focus.value.target)
    }

    private fun openMenu() {
        focusOn("settings")
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.open }
    }

    private fun chooseFromTheMenu(
        section: Int,
        entry: Int,
    ) {
        openMenu()
        highlight(section)
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.path == listOf(section) }
        highlight(entry)
        press(KeyEvent.KEYCODE_DPAD_CENTER)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.path == listOf(section) }
        press(KeyEvent.KEYCODE_BACK)
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.path.isEmpty() }
        press(KeyEvent.KEYCODE_BACK)
        compose.waitUntil(TIMEOUT_MILLIS) { !ui.menu.value.open }
    }

    private fun highlight(index: Int) {
        val offset = index - ui.menu.value.highlighted
        repeat(kotlin.math.abs(offset)) {
            press(if (offset < 0) KeyEvent.KEYCODE_DPAD_UP else KeyEvent.KEYCODE_DPAD_DOWN)
        }
        compose.waitUntil(TIMEOUT_MILLIS) { ui.menu.value.highlighted == index }
    }

    private fun captionMode(): LuxTextTrackMode = compose.runOnUiThread { player.textTracks.single().mode }

    private fun liveLabel(): String? = ui.controls.value["live"]?.labelKey

    private fun seekBarPosition(): Double = ui.controls.value["seek_bar"]?.range?.now ?: 0.0

    private fun awaitLive(condition: () -> Boolean) {
        try {
            compose.waitUntil(TIMEOUT_MILLIS) {
                assertNull(player.playbackState.value.error)
                condition()
            }
        } catch (timeout: ComposeTimeoutException) {
            throw AssertionError(liveState(), timeout)
        }
    }

    private fun liveState(): String {
        val engine =
            compose.runOnUiThread {
                "edge=${player.isAtLiveEdge} latency=${player.liveLatency} seekable=${player.seekable} " +
                    "ready=${player.readyState} time=${player.currentTime}"
            }
        val controls = listOf("play_pause", "seek_bar", "live").map { ui.controls.value[it] }
        return "focus=${ui.focus.value.target} phase=${ui.modes.value.phase} $engine $controls"
    }

    private fun livePlaylist(): ByteArray {
        val (map, first, second) = LIVE_SEGMENTS
        val period = "#EXT-X-MAP:URI=\"$map\"\n#EXTINF:0.96,\n$first\n#EXTINF:1.0,\n$second\n"
        val header = "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:0\n"
        return (header + List(LIVE_PERIODS) { period }.joinToString("#EXT-X-DISCONTINUITY\n")).toByteArray()
    }

    private fun volume(): Double = ui.controls.value["volume"]?.range?.now ?: 0.0
}
