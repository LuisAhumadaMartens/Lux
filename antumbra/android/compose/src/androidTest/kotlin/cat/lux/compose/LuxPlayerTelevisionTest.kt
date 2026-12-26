package cat.lux.compose

import android.view.KeyEvent
import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxUiEffect
import cat.lux.LuxUiIntent
import cat.lux.LuxUiLayout
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiEffectListener
import cat.lux.core.LuxUiHostEffect
import org.junit.After
import org.junit.Assert.assertEquals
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

    private fun focusOn(name: String) {
        for (key in SWEEP) {
            if (ui.focus.value.target == name) {
                return
            }
            press(key)
        }
        assertEquals(name, ui.focus.value.target)
    }

    private fun volume(): Double = ui.controls.value["volume"]?.range?.now ?: 0.0
}
