package cat.lux.compose

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.size
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.test.assertCountEquals
import androidx.compose.ui.test.assertTextEquals
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onAllNodesWithTag
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.LuxUiLayout
import cat.lux.LuxUiSlot
import cat.lux.core.LuxUiControlKind
import cat.lux.core.LuxUiControls
import cat.lux.core.LuxUiLayoutItem
import cat.lux.core.LuxUiLayoutItemKind
import cat.lux.core.LuxUiLayoutRegion
import cat.lux.core.LuxUiRange
import cat.lux.core.LuxUiThemeLayout
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

private const val TITLE = "Tears of Steel"
private const val PIXEL = 1f

@RunWith(AndroidJUnit4::class)
class LuxLayoutChromeTest {
    @get:Rule
    val compose = createComposeRule()

    private val progress = item(LuxUiLayoutItemKind.Progress, grow = true, controls = listOf("seek_bar"))
    private val gap = item(LuxUiLayoutItemKind.Spacer, grow = true)
    private val primary = item(LuxUiLayoutItemKind.TimePrimary)
    private val secondary = item(LuxUiLayoutItemKind.TimeSecondary)
    private val heading = item(LuxUiLayoutItemKind.Title)

    private val hybrid =
        layout(
            "hybrid",
            region("top", null, listOf(heading, gap, slot("top_trailing", "settings", "volume"))),
            region("centre", null, listOf(slot("centre", "play_pause"))),
            region(
                "bottom",
                null,
                listOf(slot("leading", "live"), gap, secondary, slot("trailing", "mute", "fullscreen")),
            ),
            region("edge", "bare", listOf(progress)),
        )

    private val inline =
        layout(
            "inline",
            region(
                "bottom",
                "band",
                listOf(
                    slot("leading", "play_pause", "mute", "volume"),
                    primary,
                    progress,
                    secondary,
                    slot("trailing", "settings", "fullscreen"),
                ),
            ),
        )

    private val television =
        layout(
            "two_row_tv",
            region("top", null, listOf(heading)),
            region(
                "bottom",
                "band",
                listOf(progress),
                listOf(
                    slot("leading", "play_pause"),
                    primary,
                    gap,
                    slot("trailing", "settings", "mute", "volume", "fullscreen"),
                ),
            ),
        )

    private fun show(
        layout: LuxUiThemeLayout,
        device: LuxUiLayout = LuxUiLayout.Mobile,
        title: String? = TITLE,
        adActive: Boolean = false,
    ): LuxChromeFixture {
        val fixture = LuxChromeFixture(modes(layout = device, adActive = adActive))
        fixture.themeLayout.value = layout
        fixture.controls.value = LuxUiControls(1, defaultControls() + volumeControl())
        compose.setContent {
            Box(modifier = Modifier.size(360.dp, 400.dp)) {
                LuxPlayerChrome(fixture.state, title = title)
            }
        }
        compose.waitForIdle()
        return fixture
    }

    @Test
    fun theRegionsOfALayoutAreDrawnWhereTheirNamesPlaceThem() {
        show(hybrid)

        val player = bounds("player")
        val top = bounds("region_top")
        val centre = bounds("region_centre")
        val bottom = bounds("region_bottom")
        val edge = bounds("region_edge")
        assertEquals(player.top, top.top, PIXEL)
        assertEquals(player.left, top.left, PIXEL)
        assertEquals(player.right, top.right, PIXEL)
        assertEquals(player.center.x, centre.center.x, PIXEL)
        assertEquals(player.center.y, centre.center.y, PIXEL)
        assertTrue(centre.width < player.width / 2)
        assertEquals(edge.top, bottom.bottom, PIXEL)
        assertEquals(player.bottom, edge.bottom, PIXEL)
        assertTrue(centre.contains(bounds("play_pause").center))
        assertTrue(top.contains(bounds("settings").center))
        assertTrue(bottom.contains(bounds("mute").center))
        compose.onNodeWithTag("control_bar", useUnmergedTree = true).assertExists()
    }

    @Test
    fun theItemsOfARowAreDrawnInOrderWithTheGrowingItemBetweenThem() {
        show(hybrid)

        val top = bounds("region_top")
        val title = bounds("title")
        val settings = bounds("settings")
        assertTrue(title.right <= settings.left)
        assertTrue(top.right - settings.right < settings.width)
        assertTrue(settings.left - title.right > settings.width)
        compose.onNodeWithTag("title").assertTextEquals(TITLE)

        val time = bounds("time")
        val mute = bounds("mute")
        val fullscreen = bounds("fullscreen")
        assertTrue(time.right <= mute.left)
        assertTrue(mute.right <= fullscreen.left)
        assertTrue(time.left - bounds("region_bottom").left > mute.width)
    }

    @Test
    fun theEdgeRegionIsFlushWithThePlayer() {
        show(hybrid)

        val player = bounds("player")
        val seek = bounds("seek_bar")
        assertEquals(player.left, seek.left, PIXEL)
        assertEquals(player.right, seek.right, PIXEL)
        assertEquals(player.bottom, seek.bottom, PIXEL)
    }

    @Test
    fun aSeekBarAloneInTheCentreRegionSpansThePlayer() {
        show(layout("centred", region("centre", null, listOf(progress))))

        assertSeekBarSpansTheCentre()
    }

    @Test
    fun aTelevisionSeekBarAloneInTheCentreRegionSpansThePlayer() {
        show(layout("centred", region("centre", null, listOf(progress))), LuxUiLayout.Tv)

        assertSeekBarSpansTheCentre()
    }

    @Test
    fun theOtherRowsOfACentreRegionWithASeekBarStayCentred() {
        show(
            layout(
                "centred",
                region("centre", null, listOf(slot("centre", "play_pause")), listOf(progress)),
            ),
        )

        val player = bounds("player")
        val play = bounds("play_pause")
        val seek = bounds("seek_bar")
        assertEquals(player.center.x, play.center.x, PIXEL)
        assertTrue(play.bottom <= seek.top)
        assertTrue(seek.width > player.width * 3 / 4)
    }

    @Test
    fun aLoneSecondaryTimeItemShowsTheReadout() {
        show(hybrid)

        compose.onAllNodesWithTag("time").assertCountEquals(1)
        compose.onNodeWithTag("time").assertTextEquals("0:01 / 10:00")
    }

    @Test
    fun aSplitPairOfTimeItemsShowsTheReadoutOnce() {
        show(inline)

        compose.onAllNodesWithTag("time").assertCountEquals(1)
        compose.onNodeWithTag("time").assertTextEquals("0:01 / 10:00")
    }

    @Test
    fun aPhoneKeepsASharedProgressBarInARowThatFits() {
        show(
            layout(
                "compact",
                region(
                    "bottom",
                    "band",
                    listOf(slot("leading", "play_pause"), progress, slot("trailing", "fullscreen")),
                ),
            ),
        )

        val seek = bounds("seek_bar")
        val play = bounds("play_pause")
        val fullscreen = bounds("fullscreen")
        assertEquals(play.center.y, seek.center.y, PIXEL)
        assertTrue(play.right <= seek.left)
        assertTrue(seek.right <= fullscreen.left)
        assertTrue(seek.width > play.width * 3)
        assertTrue(bounds("region_bottom").right - fullscreen.right < fullscreen.width)
    }

    @Test
    fun aCrowdedPhoneRowLiftsItsProgressBarAndDrawsNoVolumeSlider() {
        show(inline)

        val region = bounds("region_bottom")
        val seek = bounds("seek_bar")
        val play = bounds("play_pause")
        val mute = bounds("mute")
        val time = bounds("time")
        val settings = bounds("settings")
        val fullscreen = bounds("fullscreen")
        assertTrue(seek.bottom <= play.top)
        assertTrue(seek.width > region.width * 3 / 4)
        assertEquals(play.center.y, fullscreen.center.y, PIXEL)
        assertTrue(play.right <= mute.left)
        assertTrue(mute.right <= time.left)
        assertTrue(time.right <= settings.left)
        assertTrue(settings.right <= fullscreen.left)
        assertTrue(region.right - fullscreen.right < fullscreen.width)
        compose.onNodeWithTag("volume").assertDoesNotExist()
    }

    @Test
    fun aCrowdedRowWrapsWithoutSqueezingAControl() {
        val crowded =
            layout(
                "crowded",
                region(
                    "bottom",
                    "band",
                    listOf(
                        slot("leading", "play_pause", "mute", "a", "b", "c"),
                        primary,
                        gap,
                        slot("trailing", "d", "e", "settings", "fullscreen"),
                    ),
                ),
            )
        val fixture = show(crowded)
        compose.runOnIdle {
            val extra =
                listOf("a", "b", "c", "d", "e").mapIndexed { index, name ->
                    control(64 + index, name, LuxUiSlot.Trailing, "control.$name", "icon.play")
                }
            fixture.controls.value = LuxUiControls(2, defaultControls() + extra)
        }
        compose.waitForIdle()

        val region = bounds("region_bottom")
        val play = bounds("play_pause")
        val names = listOf("play_pause", "mute", "a", "b", "c", "d", "e", "settings", "fullscreen")
        for (name in names) {
            val box = bounds(name)
            assertEquals(name, play.width, box.width, PIXEL)
            assertEquals(name, play.height, box.height, PIXEL)
            assertTrue(name, box.left >= region.left && box.right <= region.right)
        }
        assertTrue(bounds("fullscreen").top >= play.bottom)
        assertTrue(bounds("time").right <= region.right)
    }

    @Test
    fun aTelevisionDrawsASharedProgressBarOnTheLineAboveAndTheVolumeSlider() {
        show(inline, LuxUiLayout.Tv)

        val seek = bounds("seek_bar")
        val region = bounds("region_bottom")
        val row = listOf("play_pause", "mute", "volume").map { bounds(it) }
        assertTrue(row.all { seek.bottom <= it.top })
        assertTrue(seek.width > region.width / 2)
        assertTrue(row[0].right <= row[1].left)
        assertEquals(row[0].width * 2, row[2].width, PIXEL)
    }

    @Test
    fun theTopRegionOfATelevisionLayoutIsDrawnOnlyWithATitle() {
        show(television, LuxUiLayout.Tv, title = null)

        compose.onNodeWithTag("region_top", useUnmergedTree = true).assertDoesNotExist()
        compose.onNodeWithTag("title").assertDoesNotExist()
        compose.onNodeWithTag("region_bottom", useUnmergedTree = true).assertExists()
    }

    @Test
    fun theTitleOfATelevisionLayoutIsDrawnAtTheTop() {
        show(television, LuxUiLayout.Tv)

        assertEquals(bounds("player").top, bounds("region_top").top, PIXEL)
        assertTrue(bounds("region_top").contains(bounds("title").center))
        compose.onNodeWithTag("title").assertTextEquals(TITLE)
    }

    @Test
    fun anAdHidesTheTimeAndKeepsTheAdBandAboveTheLayout() {
        show(television, LuxUiLayout.Tv, adActive = true)

        compose.onNodeWithTag("time").assertDoesNotExist()
        assertTrue(bounds("ad_band").bottom <= bounds("region_bottom").top + PIXEL)
    }

    @Test
    fun anInactiveLayoutKeepsTheBuiltInBar() {
        show(luxInactiveLayout())

        compose.onNodeWithTag("region_bottom", useUnmergedTree = true).assertDoesNotExist()
        compose.onNodeWithTag("control_bar", useUnmergedTree = true).assertExists()
        compose.onNodeWithTag("time").assertTextEquals("0:01 / 10:00")
    }

    private fun assertSeekBarSpansTheCentre() {
        val player = bounds("player")
        val region = bounds("region_centre")
        val seek = bounds("seek_bar")
        assertEquals(player.left, region.left, PIXEL)
        assertEquals(player.right, region.right, PIXEL)
        assertTrue(seek.width > player.width * 3 / 4)
        assertTrue(seek.height > 0f)
        assertTrue(seek.left >= region.left && seek.right <= region.right)
        assertEquals(player.center.x, seek.center.x, PIXEL)
        assertEquals(player.center.y, seek.center.y, PIXEL)
    }

    private fun bounds(tag: String): Rect =
        compose.onNodeWithTag(tag, useUnmergedTree = true).fetchSemanticsNode().boundsInRoot

    private fun volumeControl() =
        control(
            id = 4,
            name = "volume",
            slot = LuxUiSlot.Leading,
            labelKey = "control.volume",
            iconToken = "icon.volume_on",
            kind = LuxUiControlKind.Slider,
            range = LuxUiRange(0.0, 1.0, 0.5),
        )

    private fun item(
        kind: LuxUiLayoutItemKind,
        grow: Boolean = false,
        slot: String? = null,
        controls: List<String> = emptyList(),
    ): LuxUiLayoutItem = LuxUiLayoutItem(kind, grow, slot, controls)

    private fun slot(
        name: String,
        vararg controls: String,
    ): LuxUiLayoutItem = item(LuxUiLayoutItemKind.Slot, slot = name, controls = controls.toList())

    private fun region(
        name: String,
        surface: String?,
        vararg rows: List<LuxUiLayoutItem>,
    ): LuxUiLayoutRegion = LuxUiLayoutRegion(name, surface, rows.toList())

    private fun layout(
        name: String,
        vararg regions: LuxUiLayoutRegion,
    ): LuxUiThemeLayout = LuxUiThemeLayout(1, true, name, regions.toList(), listOf("ad_learn_more", "skip_ad"))
}
