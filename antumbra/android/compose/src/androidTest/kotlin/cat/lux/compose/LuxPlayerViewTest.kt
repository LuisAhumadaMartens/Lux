package cat.lux.compose

import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.LuxUiEffect
import cat.lux.LuxUiIntent
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiAspectRatio
import cat.lux.core.LuxUiEffectListener
import cat.lux.core.LuxUiVideoFit
import kotlin.math.roundToInt
import org.junit.Assert.assertEquals
import org.junit.Assert.assertSame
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

    private fun showPortrait(fit: LuxUiVideoFit): LuxChromeFixture {
        val fixture = LuxChromeFixture(modes().copy(videoFit = fit, pictureAspectRatio = LuxUiAspectRatio(9, 16)))
        compose.setContent {
            val host = LocalView.current
            SideEffect { composeHost = host }
            PlayerViewContent(
                state = fixture.state,
                modifier = Modifier.size(256.dp, 128.dp).testTag("player-box"),
                tokens = null,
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
    }
}
