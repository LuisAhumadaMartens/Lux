package cat.lux.compose

import android.content.res.Configuration
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.TouchInjectionScope
import androidx.compose.ui.test.click
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performMouseInput
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.LuxUiIntent
import cat.lux.LuxUiLayout
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiError
import cat.lux.core.LuxUiMenu
import cat.lux.settings.LuxSettings
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

private const val NEXT_TAP_MILLIS = 100L
private const val TOO_LATE_MILLIS = 1_000L
private const val PHONE_WIDTH_DP = 411
private const val TABLET_WIDTH_DP = 600

private val TOGGLE = Sent(LuxUiIntent.ToggleControls, 0, 0.0)
private val BACK = Sent(LuxUiIntent.Back, 0, 0.0)
private val SEEK_BACK = Sent(LuxUiIntent.SeekSteps, -1, 0.0)
private val SEEK_FORWARD = Sent(LuxUiIntent.SeekSteps, 1, 0.0)

private fun TouchInjectionScope.left(): Offset = Offset(width * 0.2f, height * 0.25f)

private fun TouchInjectionScope.right(): Offset = Offset(width * 0.8f, height * 0.25f)

private fun TouchInjectionScope.tapTwice(
    at: Offset,
    gapMillis: Long = NEXT_TAP_MILLIS,
) {
    click(at)
    advanceEventTime(gapMillis)
    click(at)
}

private fun configuration(
    smallestWidthDp: Int = PHONE_WIDTH_DP,
    touchscreen: Int = Configuration.TOUCHSCREEN_FINGER,
    uiMode: Int = Configuration.UI_MODE_TYPE_NORMAL,
): Configuration =
    Configuration().also {
        it.smallestScreenWidthDp = smallestWidthDp
        it.touchscreen = touchscreen
        it.uiMode = uiMode
    }

@OptIn(ExperimentalTestApi::class)
@RunWith(AndroidJUnit4::class)
class LuxPlayerSurfaceTapTest {
    @get:Rule
    val compose = createComposeRule()

    private fun show(
        fixture: LuxChromeFixture,
        device: LuxDeviceClass = LuxDeviceClass.Phone,
    ) {
        compose.setContent {
            CompositionLocalProvider(LocalLuxDeviceClass provides device) {
                Box(modifier = Modifier.size(360.dp, 400.dp)) {
                    LuxPlayerChrome(fixture.state)
                }
            }
        }
        compose.waitForIdle()
    }

    private fun sentAfter(
        fixture: LuxChromeFixture,
        input: TouchInjectionScope.() -> Unit,
    ): List<Sent> {
        compose.runOnIdle { fixture.sent.clear() }
        compose.onNodeWithTag("surface").performTouchInput(input)
        return compose.runOnIdle { fixture.sent.toList() }
    }

    @Test
    fun aSecondTapOnTheSameHalfSeeksOneStep() {
        val fixture = LuxChromeFixture()
        show(fixture)

        assertEquals(listOf(TOGGLE, SEEK_FORWARD), sentAfter(fixture) { tapTwice(right()) })
        assertEquals(
            listOf(TOGGLE, SEEK_BACK),
            sentAfter(fixture) {
                advanceEventTime(TOO_LATE_MILLIS)
                tapTwice(left())
            },
        )
    }

    @Test
    fun tapsThatAreNotAPairOnlyToggleTheControls() {
        val fixture = LuxChromeFixture()
        show(fixture)

        assertEquals(
            listOf(TOGGLE, TOGGLE),
            sentAfter(fixture) { tapTwice(right(), TOO_LATE_MILLIS) },
        )
        assertEquals(
            listOf(TOGGLE, TOGGLE),
            sentAfter(fixture) {
                advanceEventTime(TOO_LATE_MILLIS)
                click(left())
                advanceEventTime(NEXT_TAP_MILLIS)
                click(right())
            },
        )
    }

    @Test
    fun aThirdTapStartsAgain() {
        val fixture = LuxChromeFixture()
        show(fixture)

        val sent =
            sentAfter(fixture) {
                tapTwice(right())
                advanceEventTime(NEXT_TAP_MILLIS)
                click(right())
            }

        assertEquals(listOf(TOGGLE, SEEK_FORWARD, TOGGLE), sent)
    }

    @Test
    fun anAdBreakAnErrorAndAnOpenMenuKeepTheTap() {
        val fixture = LuxChromeFixture(modes(adActive = true))
        show(fixture)

        assertEquals(listOf(TOGGLE, TOGGLE), sentAfter(fixture) { tapTwice(right()) })

        compose.runOnIdle { fixture.modes.value = modes(error = LuxUiError(1001, true)) }
        assertEquals(
            listOf(TOGGLE, TOGGLE),
            sentAfter(fixture) {
                advanceEventTime(TOO_LATE_MILLIS)
                tapTwice(right())
            },
        )

        compose.runOnIdle {
            fixture.modes.value = modes()
            fixture.menu.value = LuxUiMenu(2, true, emptyList(), 0, null)
        }
        assertEquals(
            listOf(BACK, BACK),
            sentAfter(fixture) {
                advanceEventTime(TOO_LATE_MILLIS)
                tapTwice(left())
            },
        )
    }

    @Test
    fun theDefaultSeeksForAFingerButNotForAMouseOnATouchscreenLaptop() {
        val fixture = LuxChromeFixture()
        show(fixture, LuxDeviceClass.Desktop)

        assertEquals(listOf(TOGGLE, SEEK_FORWARD), sentAfter(fixture) { tapTwice(right()) })

        compose.runOnIdle { fixture.sent.clear() }
        compose.onNodeWithTag("surface").performMouseInput {
            advanceEventTime(TOO_LATE_MILLIS)
            click(Offset(width * 0.8f, height * 0.25f))
            advanceEventTime(NEXT_TAP_MILLIS)
            click(Offset(width * 0.8f, height * 0.25f))
        }
        compose.runOnIdle { assertEquals(listOf(TOGGLE, TOGGLE), fixture.sent.toList()) }
    }

    @Test
    fun aDisabledPreferenceTurnsTheGestureOff() {
        val fixture = LuxChromeFixture()
        fixture.state.seekTapPolicy = { LuxSeekTapPolicy(enabled = false) }
        show(fixture)

        assertEquals(listOf(TOGGLE, TOGGLE), sentAfter(fixture) { tapTwice(right()) })
    }

    @Test
    fun aMouseSeeksOnlyOnTheSelectedDeviceClass() {
        for (selected in LuxDeviceClass.entries) {
            val policy = LuxSeekTapPolicy(devices = listOf(selected.settingValue))
            for (device in LuxDeviceClass.entries) {
                assertEquals("$selected on $device", selected == device, policy.seeks(device, touch = false))
            }
        }
        assertEquals(false, LuxSeekTapPolicy(devices = emptyList()).seeks(LuxDeviceClass.Phone, touch = true))
    }

    @Test
    fun theDeviceClassFollowsTheInputAndTheScreen() {
        fun classOf(
            configuration: Configuration,
            layout: LuxUiLayout = LuxUiLayout.Mobile,
            personalComputer: Boolean = false,
        ) = luxDeviceClass(layout, configuration, personalComputer)

        assertEquals(LuxDeviceClass.Phone, classOf(configuration()))
        assertEquals(LuxDeviceClass.Tablet, classOf(configuration(smallestWidthDp = TABLET_WIDTH_DP)))
        assertEquals(LuxDeviceClass.Desktop, classOf(configuration(), personalComputer = true))
        assertEquals(
            LuxDeviceClass.Desktop,
            classOf(configuration(touchscreen = Configuration.TOUCHSCREEN_NOTOUCH)),
        )
        assertEquals(
            LuxDeviceClass.Television,
            classOf(configuration(uiMode = Configuration.UI_MODE_TYPE_TELEVISION)),
        )
        assertEquals(LuxDeviceClass.Television, classOf(configuration(), LuxUiLayout.Tv))
    }

    @Test
    fun theViewReadsTheSettingsOfItsPlayerAtEachTap() {
        val (player, ui) =
            compose.runOnUiThread {
                val player = LuxPlayer(headless = true)
                player to LuxUi(player)
            }
        lateinit var state: LuxChromeState
        compose.setContent { state = rememberLuxChromeState(ui) }

        compose.runOnIdle {
            assertEquals(LuxSeekTapPolicy(), state.seekTapPolicy())
            player.setAppSetting(LuxSettings.UI_DOUBLE_TAP_SEEK_DEVICES, listOf("tablet", "tv"))
            player.setSetting(LuxSettings.UI_DOUBLE_TAP_SEEK_ENABLED, false)
            assertEquals(LuxSeekTapPolicy(false, listOf("tablet", "tv")), state.seekTapPolicy())
            ui.close()
            assertEquals(LuxSeekTapPolicy(enabled = false), state.seekTapPolicy())
            player.close()
        }
    }
}
