package cat.lux.compose

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.MotionDurationScale
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assert
import androidx.compose.ui.test.assertContentDescriptionEquals
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.LuxUiContrast
import cat.lux.LuxUiDensity
import cat.lux.LuxUiDynamicRange
import cat.lux.LuxUiMotion
import cat.lux.LuxUiScheme
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiAnnouncement
import cat.lux.core.LuxUiAnnouncements
import cat.lux.core.LuxUiContexts
import cat.lux.core.LuxUiPhase
import cat.lux.core.LuxUiPoliteness
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@OptIn(ExperimentalTestApi::class)
@RunWith(AndroidJUnit4::class)
class LuxMotionTest {
    private val scale =
        object : MotionDurationScale {
            override var scaleFactor by mutableFloatStateOf(0f)
        }

    @get:Rule
    val compose = createComposeRule(effectContext = scale)

    @Test
    fun theViewReportsInitialAndLiveMotionPreservingHostContexts() {
        val host =
            LuxUiContexts(
                scheme = LuxUiScheme.Light,
                contrast = LuxUiContrast.High,
                density = LuxUiDensity.Tablet,
                dynamicRange = LuxUiDynamicRange.Hdr,
            )
        val player = compose.runOnUiThread { LuxPlayer(headless = true) }
        val ui = compose.runOnUiThread { LuxUi(player).also { it.reportContexts(host) } }
        try {
            compose.setContent { LuxPlayerView(ui) }
            val changes = listOf(0f to LuxUiMotion.Reduced, 0.5f to LuxUiMotion.Full, 0f to LuxUiMotion.Reduced)
            for ((factor, motion) in changes) {
                compose.runOnIdle { scale.scaleFactor = factor }
                compose.runOnIdle { assertEquals(host.copy(motion = motion), ui.contexts) }
            }
        } finally {
            compose.runOnUiThread {
                ui.close()
                player.close()
            }
        }
    }

    @Test
    fun mountedChromeKeepsSystemMotionWhenTheHostReportsNewContexts() {
        val player = compose.runOnUiThread { LuxPlayer(headless = true) }
        val ui = compose.runOnUiThread { LuxUi(player) }
        var mounted by mutableStateOf(true)
        val host = LuxUiContexts(scheme = LuxUiScheme.Light, contrast = LuxUiContrast.High)
        try {
            compose.setContent { if (mounted) LuxPlayerView(ui) }
            compose.runOnIdle {
                assertEquals(LuxUiMotion.Reduced, ui.contexts.motion)
                ui.reportContexts(host)
                assertEquals(host.copy(motion = LuxUiMotion.Reduced), ui.contexts)
                mounted = false
            }
            compose.runOnIdle { assertEquals(host, ui.contexts) }
        } finally {
            compose.runOnUiThread {
                ui.close()
                player.close()
            }
        }
    }

    @Test
    fun loadingAndBufferingExposeTheSameProgressAndLiveRegionInBothMotionModes() {
        val fixture = LuxChromeFixture()
        compose.setContent { LuxPlayerChrome(fixture.state) }
        var sequence = 0L
        for (factor in listOf(0f, 1f)) {
            compose.runOnIdle { scale.scaleFactor = factor }
            for (phase in listOf(LuxUiPhase.Loading, LuxUiPhase.Buffering)) {
                compose.runOnIdle {
                    fixture.modes.value = fixture.modes.value.copy(phase = phase, spinner = true)
                    fixture.announcements.value = LuxUiAnnouncements(++sequence, emptyList())
                }
                compose.onNodeWithTag("spinner").assert(
                    SemanticsMatcher.expectValue(
                        SemanticsProperties.ProgressBarRangeInfo,
                        ProgressBarRangeInfo.Indeterminate,
                    ),
                )
                compose.onNodeWithTag("announcer").assertDoesNotExist()
                compose.runOnIdle {
                    fixture.modes.value = fixture.modes.value.copy(phase = LuxUiPhase.Playing, spinner = false)
                    val message = LuxUiAnnouncement(++sequence, "announce.play", emptyMap(), LuxUiPoliteness.Polite)
                    fixture.announcements.value = LuxUiAnnouncements(sequence, listOf(message))
                }
                compose.onNodeWithTag("spinner").assertDoesNotExist()
                compose.onNodeWithTag("announcer").assertContentDescriptionEquals("Playing").assert(
                    SemanticsMatcher.expectValue(SemanticsProperties.LiveRegion, LiveRegionMode.Polite),
                )
            }
        }
    }
}
