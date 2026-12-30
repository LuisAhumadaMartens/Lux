package cat.lux.compose

import android.graphics.Bitmap
import android.graphics.Color
import android.os.Handler
import android.os.HandlerThread
import android.view.PixelCopy
import android.view.Surface
import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.ComposeTimeoutException
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxUiEffect
import cat.lux.LuxUiIntent
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiAspectRatio
import cat.lux.core.LuxUiEffectListener
import cat.lux.core.LuxUiVideoFit
import cat.lux.testing.LuxMediaServer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.math.roundToInt
import org.junit.Assert.assertEquals
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxPlayerViewTest {
    @get:Rule
    val compose = createComposeRule()

    private lateinit var composeHost: View

    @Test
    fun theViewDrivesTheNativeStateMachine() {
        val effects = mutableListOf<LuxUiEffect>()
        val (player, ui) =
            compose.runOnUiThread {
                val player = LuxPlayer(headless = true)
                val ui = LuxUi(player)
                ui.listener = LuxUiEffectListener { effects.add(it.kind) }
                ui.send(LuxUiIntent.ShowControls)
                player to ui
            }
        compose.setContent { Box(modifier = Modifier.size(360.dp, 400.dp)) { LuxPlayerView(ui) } }

        compose.onNodeWithTag("mute").performClick()
        compose.waitUntil(TIMEOUT_MILLIS) { ui.controls.value["mute"]?.pressed == true }
        compose.onNodeWithTag("mute").assertIsOn()
        compose.onNodeWithTag("fullscreen").performClick()
        compose.waitUntil(TIMEOUT_MILLIS) { effects.isNotEmpty() }

        compose.runOnIdle {
            assertEquals(listOf(LuxUiEffect.RequestPresentation), effects)
        }
        compose.runOnUiThread {
            ui.close()
            player.close()
        }
    }

    @Test
    fun aNewStateMachineReceivesTheVideoSurface() {
        val received = mutableListOf<LuxUi>()
        val players = compose.runOnUiThread { List(2) { LuxPlayer(headless = true) } }
        val machines = compose.runOnUiThread { players.map { LuxUi(it) } }
        var shown by mutableStateOf(machines[0])
        compose.setContent {
            val ui = shown
            Box(modifier = Modifier.size(360.dp, 400.dp)) {
                LuxPlayerView(ui, onSurface = { surface -> if (surface != null) received.add(ui) })
            }
        }

        compose.waitUntil(TIMEOUT_MILLIS) { received.lastOrNull() === machines[0] }
        compose.runOnUiThread { shown = machines[1] }
        compose.waitUntil(TIMEOUT_MILLIS) { received.lastOrNull() === machines[1] }

        compose.runOnUiThread {
            machines.forEach { it.close() }
            players.forEach { it.close() }
        }
    }

    @Test
    fun aSurfaceCallbackStaysTheArgumentAfterTheTokens() {
        val received = mutableListOf<String>()
        val players = compose.runOnUiThread { List(4) { LuxPlayer(headless = true) } }
        val machines = compose.runOnUiThread { players.map { LuxUi(it) } }
        fun record(name: String): (Surface?) -> Unit = { surface -> if (surface != null) received.add(name) }
        val positional = record("positional")
        val trailing = record("trailing")
        val captioned = record("captioned")
        val titled = record("titled")
        compose.setContent {
            val box = Modifier.size(360.dp, 100.dp)
            Column {
                LuxPlayerView(machines[0], box, null, positional)
                LuxPlayerView(machines[1], box) { surface -> trailing(surface) }
                LuxPlayerView(machines[2], {}, box, null, captioned)
                LuxPlayerView(machines[3], "Title", box, null, titled)
            }
        }

        compose.waitUntil(TIMEOUT_MILLIS) { received.toSet().size == machines.size }

        compose.runOnUiThread {
            machines.forEach { it.close() }
            players.forEach { it.close() }
        }
    }

    @Test
    fun containCentresAPortraitSurfaceInsideTheWidePlayer() {
        showPortrait(LuxUiVideoFit.Contain)

        assertSurfaceBounds { box -> IntSize(box.height * 9 / 16, box.height) }
    }

    @Test
    fun coverCentresAnOversizedPortraitSurfaceAcrossTheWidePlayer() {
        showPortrait(LuxUiVideoFit.Cover)

        assertSurfaceBounds { box -> IntSize(box.width, (box.width * 16 + 8) / 9) }
    }

    @Test
    fun stretchMatchesThePlayerBoxForAPortraitPicture() {
        showPortrait(LuxUiVideoFit.Stretch)

        assertSurfaceBounds { box -> box }
    }

    @Test
    fun aPictureRatioChangeResizesTheExistingSurface() {
        val fixture = showPortrait(LuxUiVideoFit.Contain)
        val portrait = assertSurfaceBounds { box -> IntSize(box.height * 9 / 16, box.height) }

        compose.runOnIdle {
            fixture.modes.value = fixture.modes.value.copy(pictureAspectRatio = LuxUiAspectRatio(1, 1))
        }

        val square = assertSurfaceBounds { box -> IntSize(box.height, box.height) }
        assertSame(portrait, square)
    }

    @Test
    fun aRotatedClipPlaysUprightIntoAnUprightSurface() {
        playRotatedClip(looping = true) { player, ui ->
            assertDrawnUpright(player)

            compose.runOnUiThread { player.pause() }
            assertEquals(LuxUiAspectRatio(9, 16), ui.modes.value.pictureAspectRatio)
            assertSurfaceBounds { box -> IntSize(box.height * 9 / 16, box.height) }
        }
    }

    @Test
    fun aShortClipPlayedOnceLeavesAPictureOnTheSurface() {
        playRotatedClip(looping = false) { player, _ ->
            compose.waitUntil(TIMEOUT_MILLIS) { compose.runOnUiThread { player.ended } }

            assertDrawnUpright(player)
        }
    }

    private fun playRotatedClip(looping: Boolean, verify: (LuxPlayer, LuxUi) -> Unit) {
        val clip =
            InstrumentationRegistry.getInstrumentation().context.assets.open("rotated_270.mp4").use { it.readBytes() }
        LuxMediaServer(mapOf("/video.mp4" to clip)).use { server ->
            val (player, ui) =
                compose.runOnUiThread {
                    val player = LuxPlayer()
                    player to LuxUi(player)
                }
            var shown by mutableStateOf(true)
            compose.setContent {
                val host = LocalView.current
                SideEffect { composeHost = host }
                if (shown) {
                    LuxPlayerView(
                        ui,
                        modifier = Modifier.size(256.dp, 128.dp).testTag("player-box"),
                        onSurface = { player.setVideoSurface(it) },
                    )
                }
            }
            compose.runOnUiThread {
                player.source = server.url("/video.mp4")
                player.loop = looping
                player.play()
            }

            verify(player, ui)

            compose.runOnUiThread { shown = false }
            compose.waitForIdle()
            compose.runOnUiThread {
                ui.close()
                player.close()
            }
        }
    }

    private fun assertDrawnUpright(player: LuxPlayer) {
        val expected = UPRIGHT_BARS.map { it.second }
        var drawn = emptyList<Int>()
        try {
            compose.waitUntil(TIMEOUT_MILLIS) {
                val video = compose.runOnUiThread { composeHost.videoSurfaces().singleOrNull { it.width > 0 } }
                drawn = video?.let { barColours(it) }.orEmpty()
                drawn == expected
            }
        } catch (timedOut: ComposeTimeoutException) {
            val state = compose.runOnUiThread { "at ${player.currentTime}, error ${player.error?.detail}" }
            assertEquals(state, expected, drawn)
            throw timedOut
        }
    }

    private fun barColours(video: SurfaceView): List<Int> {
        val picture = Bitmap.createBitmap(video.width, video.height, Bitmap.Config.ARGB_8888)
        val thread = HandlerThread("lux-pixel-copy").apply { start() }
        try {
            val copied = CountDownLatch(1)
            var result = PixelCopy.ERROR_UNKNOWN
            PixelCopy.request(
                video,
                picture,
                {
                    result = it
                    copied.countDown()
                },
                Handler(thread.looper),
            )
            assertTrue(copied.await(TIMEOUT_MILLIS, TimeUnit.MILLISECONDS))
            if (result != PixelCopy.SUCCESS) {
                return emptyList()
            }
        } finally {
            thread.quitSafely()
        }
        return UPRIGHT_BARS.map { (height, _) ->
            val pixel = picture.getPixel(picture.width / 4, (picture.height * height).toInt())
            Color.rgb(saturated(Color.red(pixel)), saturated(Color.green(pixel)), saturated(Color.blue(pixel)))
        }
    }

    private fun saturated(channel: Int): Int = if (channel > 127) 255 else 0

    private fun showPortrait(fit: LuxUiVideoFit): LuxChromeFixture {
        val fixture = LuxChromeFixture(modes().copy(videoFit = fit, pictureAspectRatio = LuxUiAspectRatio(9, 16)))
        compose.setContent {
            val host = LocalView.current
            SideEffect { composeHost = host }
            PlayerViewContent(
                state = fixture.state,
                modifier = Modifier.size(256.dp, 128.dp).testTag("player-box"),
                tokens = null,
                title = null,
                onSurface = {},
                captions = null,
            )
        }
        return fixture
    }

    private fun assertSurfaceBounds(expectedSize: (IntSize) -> IntSize): SurfaceView {
        val box = compose.onNodeWithTag("player-box", useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        val controls = compose.onNodeWithTag("player", useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        val taps = compose.onNodeWithTag("surface", useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        assertEquals(box, controls)
        assertEquals(box, taps)
        val boxSize = IntSize(box.width.roundToInt(), box.height.roundToInt())
        val size = expectedSize(boxSize)

        return compose.runOnIdle {
            val video = composeHost.videoSurfaces().single()
            val host = video.parent as View
            assertEquals(boxSize, IntSize(host.width, host.height))
            assertEquals(size, IntSize(video.width, video.height))
            assertEquals((boxSize.width - size.width) / 2, video.left)
            assertEquals((boxSize.height - size.height) / 2, video.top)
            video
        }
    }

    private fun View.videoSurfaces(): Sequence<SurfaceView> =
        sequence {
            when (val view = this@videoSurfaces) {
                is SurfaceView -> yield(view)
                is ViewGroup -> {
                    for (index in 0 until view.childCount) {
                        yieldAll(view.getChildAt(index).videoSurfaces())
                    }
                }
                else -> Unit
            }
        }

    private companion object {
        private const val TIMEOUT_MILLIS = 10_000L
        private val UPRIGHT_BARS =
            listOf(
                0.06f to Color.WHITE,
                0.31f to Color.GREEN,
                0.44f to Color.YELLOW,
                0.56f to Color.BLUE,
                0.94f to Color.BLACK,
            )
    }
}
