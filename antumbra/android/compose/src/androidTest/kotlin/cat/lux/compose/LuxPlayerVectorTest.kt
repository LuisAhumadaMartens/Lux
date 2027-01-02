package cat.lux.compose

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalResources
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.DeviceConfigurationOverride
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.ForcedSize
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assert
import androidx.compose.ui.test.assertContentDescriptionEquals
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertIsEnabled
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.assertIsNotSelected
import androidx.compose.ui.test.assertIsOff
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.assertTextEquals
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasContentDescription
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithTag
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.LuxUiLayout
import cat.lux.LuxUiPresentation
import cat.lux.core.LuxUiAdOwner
import cat.lux.core.LuxUiControl
import cat.lux.core.LuxUiControlKind
import cat.lux.core.LuxUiMenuNode
import cat.lux.core.LuxUiMenuNodeKind
import cat.lux.core.LuxUiPoliteness
import cat.lux.core.LuxUiSeekBar
import cat.lux.core.LuxUiSkip
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

private val AD_CONTROLS = setOf("skip_ad", "ad_learn_more")
private val PHONE_SIZE = DpSize(360.dp, 740.dp)
private val LANDSCAPE_SIZE = DpSize(960.dp, 540.dp)

@OptIn(ExperimentalTestApi::class)
@RunWith(AndroidJUnit4::class)
class LuxPlayerVectorTest {
    @get:Rule
    val compose = createComposeRule()

    private var shown by mutableStateOf<LuxUiVector?>(null)
    private lateinit var strings: LuxStrings

    @Test
    fun everySharedVectorIsDrawnAsItsViewModelSays() = forEachVector(null) { draws(it) }

    @Test
    fun everySharedVectorIsDrawnInThePhoneLayout() = forEachVector(LuxUiLayout.Mobile) { draws(it) }

    @Test
    fun everySharedVectorIsDrawnInTheTelevisionLayout() = forEachVector(LuxUiLayout.Tv) { draws(it) }

    @Test
    fun everyActionInThePhoneLayoutHasALabelAndAFullSizeTarget() = forEachVector(LuxUiLayout.Mobile) { scan(it) }

    @Test
    fun everyActionInTheTelevisionLayoutHasALabelAndAFullSizeTarget() = forEachVector(LuxUiLayout.Tv) { scan(it) }

    private fun forEachVector(layout: LuxUiLayout?, check: (LuxUiVector) -> Unit) {
        val vectors = LuxUiVectors.load().map { if (layout == null) it else it.inLayout(layout) }
        val failures = mutableListOf<AssertionError>()
        compose.setContent { Player() }
        for (vector in vectors) {
            shown = vector
            compose.waitForIdle()
            try {
                check(vector)
            } catch (failure: AssertionError) {
                failures += AssertionError("${vector.name} (${vector.modes.layout}): ${failure.message}", failure)
            }
        }
        if (failures.isNotEmpty()) {
            throw AssertionError(failures.joinToString("\n") { it.message.orEmpty() }).apply {
                failures.forEach(::addSuppressed)
            }
        }
    }

    @Composable
    private fun Player() {
        val resources = LocalResources.current
        strings = remember(resources) { LuxStrings(resources) }
        val vector = shown ?: return
        val size = if (vector.modes.layout == LuxUiLayout.Mobile) PHONE_SIZE else LANDSCAPE_SIZE
        DeviceConfigurationOverride(DeviceConfigurationOverride.ForcedSize(size)) {
            key(vector) {
                val state = remember { vector.state() }
                Box(modifier = Modifier.fillMaxSize().background(Color.Black)) {
                    LuxPlayerChrome(state)
                }
            }
        }
    }

    private fun draws(vector: LuxUiVector) {
        val modes = vector.modes
        val suspended = modes.presentation == LuxUiPresentation.PictureInPicture || modes.pictureInPicture.suspended
        present("control_bar", !suspended && modes.chromeVisible)
        present("ad_band", !suspended && modes.ad.active)
        present("spinner", !suspended && modes.spinner)
        present("error", !suspended && modes.error != null)
        present("menu", !suspended && vector.menu.open)

        for (control in vector.controls.items) {
            val inAdBand = control.name in AD_CONTROLS
            val leftToDevice = modes.layout == LuxUiLayout.Mobile && control.name == "volume"
            val drawn =
                !suspended &&
                    control.visible &&
                    if (inAdBand) modes.ad.active else modes.chromeVisible && !leftToDevice
            present(control.name, drawn)
            if (drawn) {
                matches(control)
            }
        }

        if (!suspended && vector.menu.open) {
            drawsMenu(vector)
        }
        if (!suspended && modes.ad.active) {
            drawsAdText(vector)
        }
        if (!suspended && modes.error != null) {
            compose.onNode(hasText(strings.text("error.title"))).assertExists()
        }
        if (!suspended && modes.chromeVisible) {
            drawsTime(vector.seekBar)
        }
        announces(vector)
    }

    private fun present(tag: String, expected: Boolean) {
        compose.onAllNodesWithTag(tag).assertCountEquals(if (expected) 1 else 0)
    }

    private fun matches(control: LuxUiControl) {
        val node = compose.onNodeWithTag(control.name)
        val builtIn = control.labelKey.startsWith("control.")
        assertTrue("${control.labelKey} has no string", !builtIn || strings.has(control.labelKey))
        val label = if (strings.has(control.labelKey)) strings.text(control.labelKey) else control.name
        if (control.kind == LuxUiControlKind.Slider) {
            node.assertContentDescriptionEquals(label)
            node.assert(defines(SemanticsActions.SetProgress.name, control.enabled))
            control.valueText?.let {
                node.assert(SemanticsMatcher.expectValue(SemanticsProperties.StateDescription, strings.text(it)))
            }
        } else {
            node.assert(hasContentDescription(label) or hasText(label))
            val pressed = control.pressed
            if (pressed == null) {
                node.assert(SemanticsMatcher.keyNotDefined(SemanticsProperties.ToggleableState))
            } else if (pressed) {
                node.assertIsOn()
            } else {
                node.assertIsOff()
            }
            if (control.enabled) {
                val expanded = control.expanded
                node.assert(defines(SemanticsActions.Collapse.name, expanded == true))
                node.assert(defines(SemanticsActions.Expand.name, expanded == false))
            }
        }
        if (control.enabled) {
            node.assertIsEnabled()
        } else {
            node.assertIsNotEnabled()
        }
    }

    private fun defines(action: String, expected: Boolean): SemanticsMatcher =
        SemanticsMatcher("$action defined is $expected") { node ->
            node.config.any { it.key.name == action } == expected
        }

    private fun drawsMenu(vector: LuxUiVector) {
        var menu: LuxUiMenuNode = requireNotNull(vector.menu.root)
        for (index in vector.menu.path) {
            menu = menu.children[index]
        }
        val inMenu = hasAnyAncestor(hasTestTag("menu"))
        if (vector.menu.path.isNotEmpty()) {
            compose.onNode(inMenu and hasText(strings.text(menu.labelKey, menu.labelArgs))).assert(hasClickAction())
        }
        for (child in menu.children) {
            val row = compose.onNode(inMenu and hasText(strings.text(child.labelKey, child.labelArgs)))
            row.assert(hasClickAction())
            when (child.kind) {
                LuxUiMenuNodeKind.Choice -> if (child.selected) row.assertIsSelected() else row.assertIsNotSelected()
                LuxUiMenuNodeKind.Toggle -> if (child.selected) row.assertIsOn() else row.assertIsOff()
                LuxUiMenuNodeKind.Submenu -> Unit
            }
        }
    }

    private fun drawsAdText(vector: LuxUiVector) {
        val ad = vector.modes.ad
        if (ad.owner != LuxUiAdOwner.Ui) {
            return
        }
        if (ad.showPodPosition && ad.podSize > 0) {
            val position = strings.text("ad.pod_position", mapOf("index" to ad.podIndex, "count" to ad.podSize))
            compose.onNode(hasText(position)).assertExists()
        }
        if (ad.showCountdown && ad.skip == LuxUiSkip.Waiting) {
            val countdown = strings.text("ad.countdown", mapOf("seconds" to ad.countdownSeconds))
            compose.onNode(hasText(countdown)).assertExists()
        }
    }

    private fun announces(vector: LuxUiVector) {
        val latest = vector.announcements.queue.lastOrNull()
        if (latest == null) {
            present("announcer", false)
            return
        }
        assertTrue("${latest.key} has no string", strings.has(latest.key))
        val mode =
            if (latest.politeness == LuxUiPoliteness.Assertive) LiveRegionMode.Assertive else LiveRegionMode.Polite
        compose
            .onNodeWithTag("announcer")
            .assertContentDescriptionEquals(strings.text(latest.key, latest.args))
            .assert(SemanticsMatcher.expectValue(SemanticsProperties.LiveRegion, mode))
    }

    private fun drawsTime(seekBar: LuxUiSeekBar) {
        val time = luxTimeText(seekBar, seekBar.playhead.anchorUs, strings)
        if (time.isNotEmpty()) {
            compose.onNodeWithTag("time").assertTextEquals(time)
        }
    }

    private fun scan(vector: LuxUiVector) {
        val actionable =
            SemanticsMatcher("can be acted on") {
                SemanticsActions.OnClick in it.config || SemanticsActions.SetProgress in it.config
            }
        for (node in compose.onAllNodes(actionable).fetchSemanticsNodes()) {
            val name = node.config.getOrNull(SemanticsProperties.TestTag) ?: label(node)
            assertTrue("$name has no label", label(node).isNotBlank())
            val minimum = with(node.layoutInfo.density) { 48.dp.roundToPx() }
            assertTrue(
                "$name is ${node.size.width} by ${node.size.height} px, below $minimum",
                node.size.width >= minimum && node.size.height >= minimum,
            )
        }
    }

    private fun label(node: SemanticsNode): String {
        val described = node.config.getOrNull(SemanticsProperties.ContentDescription).orEmpty()
        val written = node.config.getOrNull(SemanticsProperties.Text).orEmpty().map { it.text }
        return (described + written).joinToString(" ")
    }
}
