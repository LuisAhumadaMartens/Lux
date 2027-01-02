package cat.lux.compose

import android.os.Build
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.toPixelMap
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.assertContentDescriptionEquals
import androidx.compose.ui.test.assertHeightIsEqualTo
import androidx.compose.ui.test.assertTextEquals
import androidx.compose.ui.test.assertWidthIsEqualTo
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.click
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performKeyInput
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.pressKey
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.LuxUiGamut
import cat.lux.LuxUiIntent
import cat.lux.LuxUiLayout
import cat.lux.core.LuxUiControls
import cat.lux.core.LuxUiFocus
import cat.lux.core.LuxUiError
import cat.lux.core.LuxUiMenu
import cat.lux.core.LuxUiMenuNode
import cat.lux.core.LuxUiMenuNodeKind
import cat.lux.core.LuxUiThemeColor
import cat.lux.core.LuxUiThemeTokens
import cat.lux.designtokens.ColorSpace
import cat.lux.designtokens.Overrides
import cat.lux.designtokens.Rgb
import cat.lux.designtokens.ThemeTokenId
import cat.lux.designtokens.Tokens
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeFalse
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import cat.lux.designtokens.Color as TokenColor

@RunWith(AndroidJUnit4::class)
class LuxPlayerChromeTest {
    @get:Rule
    val compose = createComposeRule()

    private fun show(
        fixture: LuxChromeFixture,
        tokens: Tokens? = null,
        probe: ((String) -> Unit)? = null,
    ) {
        compose.setContent { Chrome(fixture, tokens, probe) }
        compose.waitForIdle()
    }

    @Composable
    private fun Chrome(
        fixture: LuxChromeFixture,
        tokens: Tokens?,
        probe: ((String) -> Unit)?,
    ) {
        CompositionLocalProvider(LocalLuxRecompositionProbe provides probe) {
            Box(modifier = Modifier.size(360.dp, 400.dp)) {
                LuxPlayerChrome(fixture.state, tokens = tokens)
            }
        }
    }

    @Test
    fun buttonsActivateTheirControl() {
        val fixture = LuxChromeFixture()
        show(fixture)

        compose.onNodeWithTag("play_pause").assertContentDescriptionEquals("Play").performClick()
        compose.onNodeWithTag("mute").performClick()

        compose.runOnIdle {
            assertEquals(
                listOf(Sent(LuxUiIntent.Activate, 1, 0.0), Sent(LuxUiIntent.Activate, 3, 0.0)),
                fixture.sent,
            )
        }
    }

    @Test
    fun theSeekBarSeeksFromAccessibilityAndScrubsFromTouch() {
        val fixture = LuxChromeFixture()
        show(fixture)

        compose.onNodeWithTag("seek_bar").performSemanticsAction(SemanticsActions.SetProgress) { it(0.5f) }
        compose.runOnIdle {
            assertEquals(listOf(Sent(LuxUiIntent.SeekToFraction, 0, 0.5)), fixture.sent)
            fixture.sent.clear()
        }

        compose.onNodeWithTag("seek_bar").performTouchInput {
            down(Offset(width * 0.25f, centerY))
            moveTo(Offset(width * 0.75f, centerY))
            up()
        }
        compose.runOnIdle {
            assertEquals(
                listOf(LuxUiIntent.ScrubBegin, LuxUiIntent.ScrubMove, LuxUiIntent.ScrubEnd),
                fixture.sent.map { it.intent },
            )
            assertEquals(0.25, fixture.sent[0].value, 0.01)
            assertEquals(0.75, fixture.sent[1].value, 0.01)
        }
    }

    @Test
    fun menuItemsPickByIndexAndTheHeaderGoesBack() {
        val captions =
            node("captions", "menu.captions", LuxUiMenuNodeKind.Submenu, children = listOf(off()))
        val root =
            node(
                "root",
                "control.settings",
                LuxUiMenuNodeKind.Submenu,
                children = listOf(node("speed", "menu.speed", LuxUiMenuNodeKind.Submenu), captions),
            )
        val fixture = LuxChromeFixture()
        fixture.menu.value = LuxUiMenu(1, true, emptyList(), 0, root)
        show(fixture)

        compose.onNodeWithText("Captions").performClick()
        compose.runOnIdle {
            assertEquals(listOf(Sent(LuxUiIntent.MenuPick, 1, 0.0)), fixture.sent)
            fixture.sent.clear()
            fixture.menu.value = LuxUiMenu(2, true, listOf(1), 0, root)
        }

        compose.onNodeWithText("Off").performClick()
        compose.onNodeWithText("Captions").performClick()
        compose.runOnIdle {
            assertEquals(
                listOf(Sent(LuxUiIntent.MenuPick, 0, 0.0), Sent(LuxUiIntent.MenuBack, 0, 0.0)),
                fixture.sent,
            )
        }
    }

    @Test
    fun hiddenChromeKeepsTheAdBandAndItsSkipControl() {
        val fixture = LuxChromeFixture(modes(chromeVisible = false, adActive = true))
        fixture.controls.value =
            LuxUiControls(
                1,
                defaultControls() +
                    control(9, "skip_ad", cat.lux.LuxUiSlot.Trailing, "control.skip_ad", "icon.skip_ad"),
            )
        show(fixture)

        compose.onNodeWithTag("play_pause").assertDoesNotExist()
        compose.onNodeWithText("Ad 1 of 2").assertExists()
        compose.onNodeWithText("Skip in 5 seconds").assertExists()
        compose.onNodeWithTag("skip_ad").performClick()
        compose.runOnIdle { assertEquals(listOf(Sent(LuxUiIntent.Activate, 9, 0.0)), fixture.sent) }
    }

    @Test
    fun errorsNameTheirCategoryAndCode() {
        show(LuxChromeFixture(modes(error = LuxUiError(1001, true))))

        compose.onNodeWithText("Playback error").assertExists()
        compose.onNodeWithText("Network error 1001.").assertExists()
    }

    @Test
    fun tappingThePictureTogglesTheControls() {
        val fixture = LuxChromeFixture()
        show(fixture)

        compose.onNodeWithTag("surface").performTouchInput { click(Offset(centerX, height * 0.2f)) }

        compose.runOnIdle { assertEquals(listOf(Sent(LuxUiIntent.ToggleControls, 0, 0.0)), fixture.sent) }
    }

    @OptIn(ExperimentalTestApi::class)
    @Test
    fun remoteKeysReachTheStateMachineUnderItsKeyNames() {
        val fixture = LuxChromeFixture(modes(layout = LuxUiLayout.Tv))
        show(fixture)

        compose.onNodeWithTag("player").performKeyInput {
            pressKey(Key.DirectionLeft)
            pressKey(Key.DirectionCenter)
            pressKey(Key.MediaPlayPause)
            pressKey(Key.MediaFastForward)
        }

        compose.runOnIdle {
            assertEquals(listOf("ArrowLeft", "Enter", "MediaPlayPause", "l"), fixture.keys)
            assertTrue(fixture.sent.isEmpty())
        }
    }

    @Test
    fun aTelevisionOverlayWithNothingFocusedAsksForFocusEachTimeItAppears() {
        val fixture = LuxChromeFixture(modes(layout = LuxUiLayout.Tv))
        fixture.focus.value = unfocused()
        show(fixture)
        val request = Sent(LuxUiIntent.FocusChrome, 0, 0.0)
        compose.runOnIdle { assertEquals(listOf(request), fixture.sent) }

        compose.runOnIdle { fixture.modes.value = modes(layout = LuxUiLayout.Tv, chromeVisible = false) }
        compose.waitForIdle()
        compose.runOnIdle { fixture.modes.value = modes(layout = LuxUiLayout.Tv) }

        compose.runOnIdle { assertEquals(listOf(request, request), fixture.sent) }
    }

    @Test
    fun focusIsNotAskedForUntilThePrimaryControlCanTakeIt() {
        val fixture = LuxChromeFixture(modes(layout = LuxUiLayout.Tv))
        fixture.focus.value = unfocused()
        val ready = fixture.controls.value
        fixture.controls.value =
            LuxUiControls(1, ready.items.map { if (it.name == "play_pause") it.copy(focusable = false) else it })
        show(fixture)
        compose.runOnIdle { assertTrue(fixture.sent.isEmpty()) }

        compose.runOnIdle { fixture.controls.value = ready }

        compose.runOnIdle { assertEquals(listOf(Sent(LuxUiIntent.FocusChrome, 0, 0.0)), fixture.sent) }
    }

    @Test
    fun aHandheldOverlayDoesNotTakeFocus() {
        val fixture = LuxChromeFixture()
        fixture.focus.value = unfocused()
        show(fixture)

        compose.runOnIdle { assertTrue(fixture.sent.isEmpty()) }
    }

    @OptIn(ExperimentalTestApi::class)
    @Test
    fun mediaKeysReachTheStateMachineWhileTheOverlayIsHidden() {
        val fixture = LuxChromeFixture(modes(layout = LuxUiLayout.Tv))
        show(fixture)
        compose.runOnIdle { fixture.modes.value = modes(layout = LuxUiLayout.Tv, chromeVisible = false) }
        compose.waitForIdle()

        compose.onNodeWithTag("player").performKeyInput {
            pressKey(Key.MediaPlayPause)
            pressKey(Key.MediaPlay)
            pressKey(Key.MediaPause)
            pressKey(Key.MediaRewind)
            pressKey(Key.MediaFastForward)
        }

        compose.runOnIdle {
            assertEquals(listOf("MediaPlayPause", "MediaPlay", "MediaPause", "j", "l"), fixture.keys)
        }
    }

    private fun unfocused(): LuxUiFocus = LuxUiFocus(1, null, "play_pause", emptyList())

    @Test
    fun everyActionableNodeIsLabelledAndLargeEnoughToTouch() {
        show(LuxChromeFixture())
        val minimum = with(compose.density) { 48.dp.toPx() } - 1f
        val actionable =
            hasClickAction().or(SemanticsMatcher.keyIsDefined(SemanticsActions.SetProgress))

        val nodes = compose.onAllNodes(actionable).fetchSemanticsNodes()

        assertEquals(5, nodes.size)
        for (node in nodes) {
            val bounds = node.boundsInRoot
            assertTrue("${node.config} is $bounds", bounds.width >= minimum && bounds.height >= minimum)
            val description = node.config.getOrNull(SemanticsProperties.ContentDescription).orEmpty()
            assertTrue("${node.config} has no label", description.any { it.isNotBlank() })
        }
    }

    @Test
    fun aSizeTokenResizesTheControls() {
        val overrides = Overrides().apply { lux_token_target_sminimum = 64.0 }
        show(LuxChromeFixture(), tokens = luxTokens(LuxUiLayout.Mobile, overrides))

        compose.onNodeWithTag("play_pause").assertWidthIsEqualTo(64.dp).assertHeightIsEqualTo(64.dp)
    }

    @Test
    fun aColourTokenRepaintsTheControls() {
        assumeFalse("Automated test devices do not render frames", Build.PRODUCT.contains("atd"))
        val magenta = Rgb(1.0, 0.0, 1.0)
        val overrides =
            Overrides().apply {
                lux_token_player_sbutton_sbackground = TokenColor(ColorSpace.SRGB, magenta, 1.0, magenta)
            }
        show(LuxChromeFixture(), tokens = luxTokens(LuxUiLayout.Mobile, overrides))

        val pixels = compose.onNodeWithTag("play_pause").captureToImage().toPixelMap()
        val sample = pixels[pixels.width / 2, 2]

        assertEquals(1f, sample.red, 0.02f)
        assertEquals(0f, sample.green, 0.02f)
        assertEquals(1f, sample.blue, 0.02f)
    }

    @Test
    fun aThemeThatArrivesResizesTheControls() {
        val fixture = LuxChromeFixture()
        show(fixture)

        compose.runOnIdle {
            fixture.themeTokens.value =
                LuxUiThemeTokens(1, emptyMap(), mapOf(ThemeTokenId.TargetMinimum.id to 64.0))
        }

        compose.onNodeWithTag("play_pause").assertWidthIsEqualTo(64.dp).assertHeightIsEqualTo(64.dp)
    }

    @Test
    fun oversizedThemeDimensionsUseFallbacksInTheControlsAndMenu() {
        val root =
            node(
                "root",
                "control.settings",
                LuxUiMenuNodeKind.Submenu,
                children = listOf(node("speed", "menu.speed", LuxUiMenuNodeKind.Submenu)),
            )
        val fixture = LuxChromeFixture()
        fixture.themeTokens.value =
            LuxUiThemeTokens(
                1,
                emptyMap(),
                mapOf(
                    ThemeTokenId.TargetMinimum.id to 100_000.0,
                    ThemeTokenId.SpacingSmall.id to 1e50,
                    ThemeTokenId.TypographyFont_sizeBody.id to 1e50,
                ),
            )
        show(fixture)

        val target = luxTokens(LuxUiLayout.Mobile).lux_token_target_sminimum.dp
        compose.onNodeWithTag("play_pause").assertWidthIsEqualTo(target).assertHeightIsEqualTo(target)

        compose.runOnIdle { fixture.menu.value = LuxUiMenu(1, true, emptyList(), 0, root) }
        compose.onNodeWithText("Speed").assertExists()
    }

    @Test
    fun themeSizeValidationUsesPixelDensityAndKeepsZeroSpacingAndRadius() {
        val tokens = luxTokens(LuxUiLayout.Mobile)
        val theme =
            LuxUiThemeTokens(
                1,
                emptyMap(),
                mapOf(
                    ThemeTokenId.TargetMinimum.id to 600.0,
                    ThemeTokenId.SpacingTight.id to 0.0,
                    ThemeTokenId.PlayerButtonRadius.id to 0.0,
                    ThemeTokenId.TypographyFont_sizeBody.id to 1e50,
                ),
            )

        val style = LuxStyle(tokens, Density(2f), theme)
        assertEquals(tokens.lux_token_target_sminimum.dp, style.target)
        assertEquals(600.dp, LuxStyle(tokens, Density(1f), theme).target)
        assertEquals(0.dp, style.tight)
        assertEquals(0.dp, style.buttonRadius)
        assertEquals(LuxStyle(tokens, Density(2f)).body.fontSize, style.body.fontSize)
    }

    @Test
    fun theApplicationsTokensTakePriorityOverTheTheme() {
        val fixture = LuxChromeFixture()
        fixture.themeTokens.value = LuxUiThemeTokens(1, emptyMap(), mapOf(ThemeTokenId.TargetMinimum.id to 64.0))
        val overrides = Overrides().apply { lux_token_target_sminimum = 72.0 }
        show(fixture, tokens = luxTokens(LuxUiLayout.Mobile, overrides))

        compose.onNodeWithTag("play_pause").assertWidthIsEqualTo(72.dp).assertHeightIsEqualTo(72.dp)
    }

    @Test
    fun titleFontWeightStaysInTheComposeRange() {
        val overrides = Overrides().apply { lux_token_typography_sfont_uweight_sbold = 1200.0 }
        val tokens = luxTokens(LuxUiLayout.Mobile, overrides)
        val theme = LuxUiThemeTokens(1, emptyMap(), mapOf(ThemeTokenId.TypographyFont_weightBold.id to 0.0))

        assertEquals(1000, LuxStyle(tokens, compose.density).title.fontWeight?.weight)
        assertEquals(1, LuxStyle(tokens, compose.density, theme).title.fontWeight?.weight)
    }

    @Test
    fun aThemeColourRepaintsTheControls() {
        assumeFalse("Automated test devices do not render frames", Build.PRODUCT.contains("atd"))
        val green = LuxUiThemeColor(LuxUiGamut.Srgb, 0.0, 1.0, 0.0, 1.0)
        val fixture = LuxChromeFixture()
        fixture.themeTokens.value =
            LuxUiThemeTokens(1, mapOf(ThemeTokenId.PlayerButtonBackground.id to green), emptyMap())
        show(fixture)

        val pixels = compose.onNodeWithTag("play_pause").captureToImage().toPixelMap()
        val sample = pixels[pixels.width / 2, 2]

        assertEquals(0f, sample.red, 0.02f)
        assertEquals(1f, sample.green, 0.02f)
        assertEquals(0f, sample.blue, 0.02f)
    }

    @Test
    fun positionUpdatesDoNotRecomposeTheButtons() {
        val compositions = mutableMapOf<String, Int>()
        val fixture = LuxChromeFixture()
        show(fixture, probe = { name -> compositions[name] = (compositions[name] ?: 0) + 1 })
        compose.onNodeWithTag("time").assertTextEquals("0:01 / 10:00")
        val before = compose.runOnIdle { compositions.toMap() }

        compose.runOnIdle {
            fixture.seekBar.value = seekBar(2_000_000)
            fixture.controls.value = LuxUiControls(2, listOf(seekControl(0.5)) + defaultControls().drop(1))
        }

        compose.onNodeWithTag("time").assertTextEquals("0:02 / 10:00")
        compose.runOnIdle {
            assertTrue("play_pause" in before)
            assertEquals(before, compositions)
        }
    }

    private fun off(): LuxUiMenuNode =
        node("off", "menu.captions.off", LuxUiMenuNodeKind.Choice, selected = true)

    private fun node(
        id: String,
        labelKey: String,
        kind: LuxUiMenuNodeKind,
        selected: Boolean = false,
        children: List<LuxUiMenuNode> = emptyList(),
    ): LuxUiMenuNode = LuxUiMenuNode(id, labelKey, emptyMap(), kind, selected, children)
}
