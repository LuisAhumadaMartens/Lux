package cat.lux.compose

import cat.lux.LuxUiLayout
import cat.lux.LuxUiSlot
import cat.lux.core.LuxUiControl
import cat.lux.core.LuxUiControlKind
import cat.lux.core.LuxUiLayoutItem
import cat.lux.core.LuxUiLayoutItemKind
import cat.lux.core.LuxUiLayoutRegion
import cat.lux.core.LuxUiRole
import cat.lux.core.LuxUiThemeLayout
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LuxLayoutLinesTest {
    private val progress = item(LuxUiLayoutItemKind.Progress, grow = true, controls = listOf("seek_bar"))
    private val leading = slot("leading", "play_pause", "mute", "volume")
    private val trailing = slot("trailing", "settings", "fullscreen")
    private val primary = item(LuxUiLayoutItemKind.TimePrimary)
    private val secondary = item(LuxUiLayoutItemKind.TimeSecondary)
    private val title = item(LuxUiLayoutItemKind.Title)
    private val gap = item(LuxUiLayoutItemKind.Spacer, grow = true)
    private val inline = listOf(leading, primary, progress, secondary, trailing)

    @Test
    fun aRowIsOneLineAwayFromATelevision() {
        assertEquals(listOf(inline), luxLayoutLines(inline, television = false))
    }

    @Test
    fun aSharedProgressBarTakesTheLineAboveOnATelevision() {
        assertEquals(
            listOf(listOf(progress), listOf(leading, primary, gap, secondary, trailing)),
            luxLayoutLines(inline, television = true),
        )
    }

    @Test
    fun aProgressBarAloneKeepsItsRowOnATelevision() {
        assertEquals(listOf(listOf(progress)), luxLayoutLines(listOf(progress), television = true))
        assertEquals(listOf(listOf(leading, gap, trailing)), luxLayoutLines(listOf(leading, gap, trailing), true))
    }

    @Test
    fun theReadoutBelongsToThePrimaryTimeOrToALoneSecondaryTime() {
        val split = layout(region("bottom", inline))
        val lone = layout(region("bottom", listOf(leading, gap, secondary, trailing)))

        assertTrue(luxLayoutShowsTime(split, LuxUiLayoutItemKind.TimePrimary))
        assertFalse(luxLayoutShowsTime(split, LuxUiLayoutItemKind.TimeSecondary))
        assertTrue(luxLayoutShowsTime(lone, LuxUiLayoutItemKind.TimeSecondary))
    }

    @Test
    fun aPhoneLeavesTheVolumeSliderToTheDeviceKeys() {
        val controls = listOf(control("play_pause"), control("volume"), control("pip", visible = false))

        assertEquals(setOf("play_pause"), luxLayoutControls(controls, LuxUiLayout.Mobile).keys)
        assertEquals(setOf("play_pause", "volume"), luxLayoutControls(controls, LuxUiLayout.Tv).keys)
        assertEquals(setOf("play_pause", "volume"), luxLayoutControls(controls, LuxUiLayout.Desktop).keys)
    }

    @Test
    fun onlyLinesThatDrawSomethingAreKept() {
        val top = region("top", listOf(title), listOf(gap, slot("top_trailing", "pip")))
        val bottom = region("bottom", listOf(progress), listOf(leading, primary, gap, trailing))
        val layout = layout(top, bottom)
        val controls = luxLayoutControls(listOf(control("play_pause"), control("seek_bar")), LuxUiLayout.Tv)

        assertEquals(
            emptyList<List<LuxUiLayoutItem>>(),
            luxLayoutDrawnLines(top, layout, controls, television = true, showsTime = true, titled = false),
        )
        assertEquals(
            listOf(listOf(title)),
            luxLayoutDrawnLines(top, layout, controls, television = true, showsTime = true, titled = true),
        )
        assertEquals(
            bottom.rows,
            luxLayoutDrawnLines(bottom, layout, controls, television = true, showsTime = true, titled = false),
        )
        assertEquals(
            listOf(listOf(primary, gap)),
            luxLayoutDrawnLines(
                region("bottom", listOf(primary, gap)),
                layout,
                emptyMap(),
                television = false,
                showsTime = true,
                titled = false,
            ),
        )
        assertEquals(
            emptyList<List<LuxUiLayoutItem>>(),
            luxLayoutDrawnLines(
                region("bottom", listOf(primary, gap)),
                layout,
                emptyMap(),
                television = false,
                showsTime = false,
                titled = false,
            ),
        )
    }

    @Test
    fun aRegionIsFoundByNameOnlyWhenItHoldsRows() {
        val layout = layout(region("top"), region("bottom", listOf(progress)))

        assertNull(layout.region(LUX_REGION_TOP))
        assertNull(layout.region(LUX_REGION_CENTRE))
        assertEquals(listOf(listOf(progress)), layout.region(LUX_REGION_BOTTOM)?.rows)
        assertFalse(luxInactiveLayout().active)
    }

    @Test
    fun aLineThatFitsStaysWhole() {
        assertEquals(listOf(listOf(0, 1, 2)), breaks(listOf(40, 20, 40), limit = 120))
        assertEquals(listOf(listOf(0, 1, 2)), breaks(listOf(40, 20, 40), limit = 120, lifts = setOf(1)))
        assertEquals(listOf(emptyList<Int>()), breaks(emptyList(), limit = 0))
    }

    @Test
    fun aCrowdedLineLiftsItsProgressBarAndKeepsItsPlaceOpen() {
        assertEquals(
            listOf(listOf(2), listOf(0, 1, LUX_LAYOUT_FILL, 3)),
            breaks(listOf(40, 30, 60, 40), limit = 150, times = setOf(1), lifts = setOf(2)),
        )
        assertEquals(
            listOf(listOf(0)),
            breaks(listOf(60), limit = 40, lifts = setOf(0)),
        )
    }

    @Test
    fun aCrowdedLineGivesTheReadoutsTheirOwnLine() {
        assertEquals(
            listOf(listOf(1), listOf(0, 2, 3)),
            breaks(listOf(40, 30, 0, 40), limit = 110, times = setOf(1)),
        )
        assertEquals(
            listOf(listOf(2), listOf(1), listOf(0, LUX_LAYOUT_FILL, 3)),
            breaks(listOf(40, 30, 60, 40), limit = 100, times = setOf(1), lifts = setOf(2)),
        )
    }

    @Test
    fun aLineThatStillDoesNotFitWrapsWithoutSqueezingACell() {
        assertEquals(
            listOf(listOf(0, 1), listOf(2, 3), listOf(4)),
            breaks(listOf(40, 30, 40, 40, 200), limit = 100, times = setOf(1)),
        )
        assertEquals(
            listOf(listOf(0), listOf(1), listOf(2)),
            breaks(listOf(60, 60, 60), limit = 100),
        )
    }

    private fun breaks(
        widths: List<Int>,
        limit: Int,
        times: Set<Int> = emptySet(),
        lifts: Set<Int> = emptySet(),
    ): List<List<Int>> =
        luxLayoutBreaks(widths, widths.indices.map { it in times }, widths.indices.map { it in lifts }, 10, limit)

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
        vararg rows: List<LuxUiLayoutItem>,
    ): LuxUiLayoutRegion = LuxUiLayoutRegion(name, null, rows.toList())

    private fun layout(vararg regions: LuxUiLayoutRegion): LuxUiThemeLayout =
        LuxUiThemeLayout(1, true, "test", regions.toList(), emptyList())

    private fun control(
        name: String,
        visible: Boolean = true,
    ): LuxUiControl =
        LuxUiControl(
            controlId = name.hashCode(),
            name = name,
            kind = LuxUiControlKind.Button,
            role = LuxUiRole.Button,
            slot = LuxUiSlot.Leading,
            visible = visible,
            enabled = true,
            focusable = true,
            pressed = null,
            expanded = null,
            labelKey = "",
            iconToken = "",
            range = null,
            valueText = null,
        )
}
