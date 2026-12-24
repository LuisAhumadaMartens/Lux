package cat.lux.compose

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.LuxUiEffect
import cat.lux.LuxUiIntent
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiEffectListener
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxPlayerViewTest {
    @get:Rule
    val compose = createComposeRule()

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

    private companion object {
        private const val TIMEOUT_MILLIS = 10_000L
    }
}
