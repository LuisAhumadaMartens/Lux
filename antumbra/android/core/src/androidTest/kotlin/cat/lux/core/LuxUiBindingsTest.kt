package cat.lux.core

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxUiAdEvent
import cat.lux.LuxUiAdFlag
import cat.lux.LuxUiContrast
import cat.lux.LuxUiDensity
import cat.lux.LuxUiDynamicRange
import cat.lux.LuxUiEffect
import cat.lux.LuxUiGamut
import cat.lux.LuxUiIntent
import cat.lux.LuxUiLayout
import cat.lux.LuxUiMotion
import cat.lux.LuxUiPresentation
import cat.lux.LuxUiScheme
import cat.lux.settings.LuxSettings
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxUiBindingsTest {
    private fun <T> onMain(block: () -> T): T {
        var outcome: Result<T>? = null
        InstrumentationRegistry.getInstrumentation().runOnMainSync { outcome = runCatching(block) }
        return outcome!!.getOrThrow()
    }

    @Test
    fun theNativeProjectionDecodesAndTakesIntents() {
        onMain {
            LuxPlayer(headless = true).use { player ->
                LuxUi(player, LuxUiLayout.Tv, true).use { ui ->
                    assertEquals(LuxUiPhase.Idle, ui.modes.value.phase)
                    assertEquals(LuxUiLayout.Tv, ui.modes.value.layout)
                    assertTrue(ui.modes.value.rightToLeft)
                    assertNotNull(ui.controls.value["play_pause"])
                    assertNotNull(ui.controls.value["seek_bar"])
                    assertNull(ui.menu.value.root?.children?.firstOrNull { it.id == "audio" })
                    assertTrue(ui.dispatchKey("Space"))
                    assertTrue(ui.nowUs() >= ui.seekBar.value.playhead.anchorUs)
                }
            }
        }
    }

    @Test
    fun theThemeLayoutOfTheClassIsPublishedWithItsFocusOrder() {
        onMain {
            LuxPlayer(headless = true).use { player ->
                LuxUi(player, LuxUiLayout.Tv, drawsThemeLayout = true).use { ui ->
                    val layout = ui.themeLayout.value
                    assertTrue(layout.active)
                    assertEquals("two_row_tv", layout.name)
                    assertEquals(listOf("top", "bottom"), layout.regions.map { it.name })
                    assertEquals(listOf(null, "band"), layout.regions.map { it.surface })
                    assertEquals(listOf("ad_learn_more", "skip_ad"), layout.adBand)
                    assertEquals(
                        listOf(listOf(LuxUiLayoutItemKind.Title)),
                        layout.regions.first().rows.map { row -> row.map { it.kind } },
                    )
                    val (progress, buttons) = layout.regions.last().rows
                    assertEquals(
                        listOf(LuxUiLayoutItem(LuxUiLayoutItemKind.Progress, true, null, listOf("seek_bar"))),
                        progress,
                    )
                    assertEquals(
                        listOf(
                            LuxUiLayoutItemKind.Slot,
                            LuxUiLayoutItemKind.TimePrimary,
                            LuxUiLayoutItemKind.Spacer,
                            LuxUiLayoutItemKind.Slot,
                        ),
                        buttons.map { it.kind },
                    )
                    assertEquals(listOf("leading", null, null, "trailing"), buttons.map { it.slot })
                    assertEquals(listOf(false, false, true, false), buttons.map { it.grow })
                    val placed = buttons.flatMap { it.controls }
                    assertEquals(
                        listOf("play_pause", "live", "settings", "mute", "volume", "pip", "fullscreen"),
                        placed,
                    )
                    assertEquals(
                        placed.filter { ui.controls.value[it]?.focusable == true },
                        ui.focus.value.edges.map { it.id },
                    )
                }
            }
        }
    }

    @Test
    fun legacyAndExplicitSlotRenderersKeepTheBuiltInArrangement() {
        onMain {
            LuxPlayer(headless = true).use { player ->
                val attach = listOf<() -> LuxUi>(
                    { LuxUi(player, LuxUiLayout.Tv) },
                    { LuxUi(player, LuxUiLayout.Tv, drawsThemeLayout = false) },
                )
                for (create in attach) {
                    create().use { ui ->
                        val layout = ui.themeLayout.value
                        assertFalse(layout.active)
                        assertTrue(layout.regions.isEmpty())
                        assertEquals(
                            listOf("mute", "volume", "settings", "fullscreen"),
                            ui.focus.value.edges.map { it.id },
                        )
                    }
                }
            }
        }
    }

    @Test
    fun aLiveThemeSwitchPublishesTheLayoutOfTheNewTheme() {
        val player = onMain { LuxPlayer(headless = true) }
        val ui = onMain { LuxUi(player, LuxUiLayout.Tv, drawsThemeLayout = true) }
        try {
            val before = ui.themeLayout.value

            onMain {
                player.setSetting(LuxSettings.UI_THEME_ID, "cat.lux.theme.edge")
                ui.send(LuxUiIntent.ShowControls)
            }
            InstrumentationRegistry.getInstrumentation().waitForIdleSync()

            val layout = ui.themeLayout.value
            assertTrue(layout.active)
            assertEquals("edge", layout.name)
            assertNotEquals(before.version, layout.version)
            assertEquals(listOf("bottom", "edge"), layout.regions.map { it.name })
            assertEquals(listOf("dock", "bare"), layout.regions.map { it.surface })
            assertEquals(
                listOf(LuxUiLayoutItem(LuxUiLayoutItemKind.Progress, true, null, listOf("seek_bar"))),
                layout.regions.last().rows.single(),
            )
            assertEquals(
                listOf(
                    LuxUiLayoutItemKind.Slot,
                    LuxUiLayoutItemKind.Spacer,
                    LuxUiLayoutItemKind.TimeSecondary,
                    LuxUiLayoutItemKind.Slot,
                ),
                layout.regions.first().rows.single().map { it.kind },
            )
        } finally {
            onMain {
                ui.close()
                player.close()
            }
        }
    }

    @Test
    fun customControlsAndHostEffectsCrossTheBoundary() {
        onMain {
            LuxPlayer(headless = true).use { player ->
                LuxUi(player).use { ui ->
                    val effects = mutableListOf<LuxUiHostEffect>()
                    ui.listener = LuxUiEffectListener { effects.add(it) }
                    val name = "cast \uD83D\uDCFA"
                    val controlId = ui.registerControl(name, "app.cast", "app.icon_cast")
                    ui.updateControl(name, pressed = true)

                    val control = requireNotNull(ui.controls.value[name])
                    assertEquals(controlId, control.controlId)
                    assertEquals(LuxUiControlKind.Custom, control.kind)
                    assertEquals(true, control.pressed)

                    ui.send(LuxUiIntent.ActivateCustom, controlId)
                    ui.send(LuxUiIntent.ToggleFullscreen)

                    assertEquals(
                        listOf(LuxUiEffect.CustomAction, LuxUiEffect.RequestPresentation),
                        effects.map { it.kind },
                    )
                    assertEquals(name, effects.first().text)
                    assertEquals(LuxUiPresentation.Fullscreen, effects.last().presentation)

                    ui.notifyPresentation(LuxUiPresentation.Fullscreen)
                    assertEquals(LuxUiPresentation.Fullscreen, ui.modes.value.presentation)
                }
            }
        }
    }

    @Test
    fun hostReportsReachTheNativeUi() {
        onMain {
            LuxPlayer(headless = true).use { player ->
                LuxUi(player).use { ui ->
                    for (gamut in LuxUiGamut.entries) {
                        ui.reportGamut(gamut)
                    }
                    assertEquals(false, requireNotNull(ui.controls.value["pip"]).visible)
                    ui.reportPresentationAvailable(LuxUiPresentation.PictureInPicture, true)
                    assertEquals(true, requireNotNull(ui.controls.value["pip"]).visible)
                    assertEquals(true, requireNotNull(ui.controls.value["fullscreen"]).visible)
                    ui.reportPresentationAvailable(LuxUiPresentation.Fullscreen, false)
                    assertEquals(false, requireNotNull(ui.controls.value["fullscreen"]).visible)
                    ui.reportPresentationAvailable(LuxUiPresentation.Fullscreen, true)
                    ui.reportContexts(
                        LuxUiContexts(
                            scheme = LuxUiScheme.Light,
                            contrast = LuxUiContrast.High,
                            density = LuxUiDensity.Tv,
                            motion = LuxUiMotion.Reduced,
                            dynamicRange = LuxUiDynamicRange.Hdr,
                        ),
                    )
                    assertEquals(false, ui.modes.value.ad.active)

                    ui.reportAdEvent(LuxUiProviderAdEvent(LuxUiAdEvent.BreakStart, podSize = 2))
                    ui.reportAdEvent(
                        LuxUiProviderAdEvent(
                            type = LuxUiAdEvent.AdStart,
                            flags = setOf(LuxUiAdFlag.Skippable),
                            podSize = 2,
                            positionSeconds = 0.0,
                            skipOffsetSeconds = 5.0,
                        ),
                    )

                    val ad = ui.modes.value.ad
                    assertTrue(ad.active)
                    assertEquals(LuxUiSkip.Waiting, ad.skip)
                    assertEquals(1, ad.podIndex)
                    assertEquals(2, ad.podSize)
                    assertEquals(5, ad.countdownSeconds)

                    ui.reportAdEvent(LuxUiProviderAdEvent(LuxUiAdEvent.BreakEnd))
                    assertEquals(false, ui.modes.value.ad.active)
                }
            }
        }
    }

    @Test
    fun oneUiPerPlayerIsReleasedWithItOrBeforeIt() {
        onMain {
            val before = LuxNative.diagnostics()
            val player = LuxPlayer(headless = true)
            val first = LuxUi(player)
            assertThrows(LuxException::class.java) { LuxUi(player) }
            first.close()
            val second = LuxUi(player)
            player.close()
            assertTrue(second.isClosed)
            second.close()
            assertArrayEquals(before, LuxNative.diagnostics())
        }
    }
}
