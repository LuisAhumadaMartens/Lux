package cat.lux.compose

import android.content.pm.PackageManager
import android.os.Build
import android.view.KeyEvent
import androidx.activity.ComponentActivity
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.widthIn
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PixelMap
import androidx.compose.ui.graphics.colorspace.ColorSpaces
import androidx.compose.ui.graphics.compositeOver
import androidx.compose.ui.graphics.toPixelMap
import androidx.compose.ui.test.assertTextEquals
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithTag
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.unit.Dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxUiIntent
import cat.lux.LuxUiLayout
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiLayoutRegion
import cat.lux.core.LuxUiThemeLayout
import cat.lux.settings.LuxSettings
import cat.lux.testing.LuxMediaServer
import kotlin.math.roundToInt
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeFalse
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

private const val TITLE = "Lux"
private const val MEDIA = "/audio.mp4"
private const val SEEK = "seek_bar"
private const val TIMEOUT_MILLIS = 10_000L
private const val PIXEL = 1f
private const val SHADE = 0.04f
private const val CLASSIC = "cat.lux.theme.classic"
private const val INLINE = "cat.lux.theme.inline"
private const val EDGE = "cat.lux.theme.edge"

private val BACKDROP = Color(red = 95, green = 115, blue = 133)

@RunWith(AndroidJUnit4::class)
class LuxPlayerThemeLayoutTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val style = LuxStyle(luxTokens(LuxUiLayout.Tv))
    private lateinit var server: LuxMediaServer
    private lateinit var player: LuxPlayer
    private var ui: LuxUi? = null
    private var arrange: (LuxUiThemeLayout) -> LuxUiThemeLayout = { it }
    private var maxPlayerWidth = Dp.Infinity

    @Before
    fun loadTheMedia() {
        instrumentation.setInTouchMode(false)
        val audio = instrumentation.context.assets.open("audio-aac.mp4").use { it.readBytes() }
        server = LuxMediaServer(mapOf(MEDIA to audio))
        compose.runOnUiThread {
            player = LuxPlayer(headless = true)
            player.setSetting(LuxSettings.UI_CONTROLS_AUTO_HIDE_MS, 60_000L)
            player.source = server.url(MEDIA)
            player.load()
        }
    }

    @After
    fun closeThePlayer() {
        compose.runOnUiThread {
            ui?.close()
            player.close()
        }
        server.close()
    }

    @Test
    fun theDirectionalPadWalksTheTwoRowLayoutInGraphOrderAndBack() {
        val lines = show(CLASSIC, "two_row_tv")

        assertEquals(listOf(SEEK), lines.first())
        assertEquals("play_pause", lines.last().first())
        assertEquals(2, lines.size)
        walk(lines)
        assertDrawnInGraphOrder(lines)
    }

    @Test
    fun theDirectionalPadWalksTheInlineLayoutInGraphOrderAndBack() {
        val lines = show(INLINE, "inline")

        assertEquals(listOf(SEEK), lines.first())
        assertEquals("play_pause", lines.last().first())
        assertEquals(2, lines.size)
        walk(lines)
        assertDrawnInGraphOrder(lines)
    }

    @Test
    fun aNarrowTelevisionRowRevealsEachControlInTheNativeFocusOrder() {
        maxPlayerWidth = style.target * 3
        val lines = show(INLINE, "inline")
        val controls = lines.last()
        assertEquals(listOf(SEEK), lines.first())
        assertTrue(controls.size > 3)
        val player = bounds("player")
        val targetWidth = with(compose.density) { style.target.toPx() }
        assertTrue(player.width < targetWidth * controls.size)

        focus(SEEK)
        assertEquals(controls.first(), press(KeyEvent.KEYCODE_DPAD_DOWN))
        val rowY = bounds(controls.first()).center.y
        assertTrue(bounds(SEEK).bottom <= rowY)
        for (control in controls.drop(1)) {
            assertEquals(control, press(KeyEvent.KEYCODE_DPAD_RIGHT))
            assertVisibleInRow(control, player, rowY, targetWidth)
        }
        for (control in controls.dropLast(1).reversed()) {
            assertEquals(control, press(KeyEvent.KEYCODE_DPAD_LEFT))
            assertVisibleInRow(control, player, rowY, targetWidth)
        }
        assertEquals(SEEK, press(KeyEvent.KEYCODE_DPAD_UP))
    }

    @Test
    fun theDirectionalPadWalksTheEdgeLayoutInGraphOrderAndBack() {
        val lines = show(EDGE, "edge")

        assertEquals("play_pause", lines.first().first())
        assertEquals(listOf(SEEK), lines.last())
        assertEquals(2, lines.size)
        walk(lines)
        assertDrawnInGraphOrder(lines)
    }

    @Test
    fun theDirectionalPadReachesASeekBarDrawnAloneInTheCentreRegion() {
        arrange = ::seekBarInTheCentre
        val lines = show(CLASSIC, "two_row_tv")

        val player = bounds("player")
        val seek = bounds(SEEK)
        assertTrue(bounds("region_centre").contains(seek.center))
        assertTrue(seek.width > player.width * 3 / 4)
        assertTrue(seek.height > 0f)
        assertEquals(player.center.x, seek.center.x, PIXEL)
        assertEquals(player.center.y, seek.center.y, PIXEL)
        assertTrue(seek.bottom <= bounds("region_bottom").top)
        assertEquals(listOf(SEEK), lines.first())
        walk(lines)
        assertDrawnInGraphOrder(lines)
        focus(SEEK)
        assertEquals(SEEK, press(KeyEvent.KEYCODE_DPAD_RIGHT))
        assertEquals("play_pause", press(KeyEvent.KEYCODE_DPAD_DOWN))
        assertEquals(SEEK, press(KeyEvent.KEYCODE_DPAD_UP))
    }

    @Test
    fun aLiveThemeSwitchRedrawsTheLayoutAndKeepsTheWalkInGraphOrder() {
        show(CLASSIC, "two_row_tv")
        val classic = bounds(SEEK)

        val lines = select(EDGE, "edge")

        compose.waitUntil(TIMEOUT_MILLIS) { exists("region_edge") }
        assertTrue(bounds(SEEK).top > classic.top)
        assertEquals(bounds("player").bottom, bounds(SEEK).bottom, PIXEL)
        walk(lines)
        assertDrawnInGraphOrder(lines)
    }

    @Test
    fun theTelevisionLayoutOfEveryThemeIsDrawnOverTheVideoWithAFocusRing() {
        assumeTrue("The tv layouts are drawn at the size of a television", television())
        assumeFalse("Automated test devices do not render frames", Build.PRODUCT.contains("atd"))
        show(CLASSIC, "two_row_tv")

        for ((theme, layout) in listOf(CLASSIC to "two_row_tv", INLINE to "inline", EDGE to "edge")) {
            select(theme, layout)
            focus("fullscreen")
            compose.waitForIdle()
            val player = bounds("player")
            val bottom = bounds("region_bottom")
            val focused = bounds("fullscreen")
            val unfocused = bounds("play_pause")
            val ring = with(compose.density) { style.tight.toPx() } / 4f
            val pixels = compose.onNodeWithTag("player").captureToImage().toPixelMap()
            val scrim = style.scrim.compositeOver(BACKDROP)

            assertShade(layout, BACKDROP, pixels.at(player, player.center.x, player.height * 0.4f))
            assertShade(layout, scrim, pixels.at(player, bottom.left + 2f, bottom.top + 2f))
            assertShade(layout, style.focusRing, pixels.at(player, focused.center.x, focused.top + ring))
            assertFalse(layout, near(style.focusRing, pixels.at(player, unfocused.center.x, unfocused.top + ring)))
            assertEquals(layout, player.bottom, lowest().bottom, PIXEL)
            assertEquals(layout, player.left, bottom.left, PIXEL)
            assertEquals(layout, player.right, bottom.right, PIXEL)
            assertTrue(layout, focused.right <= bottom.right && focused.bottom <= bottom.bottom)
        }
    }

    @Test
    fun theTitleOfTheTwoRowLayoutIsDrawnAcrossTheTopOfATelevision() {
        assumeTrue("The tv layouts are drawn at the size of a television", television())
        show(CLASSIC, "two_row_tv")

        val player = bounds("player")
        val top = bounds("region_top")
        assertEquals(player.top, top.top, PIXEL)
        assertEquals(player.width, top.width, PIXEL)
        assertTrue(top.bottom < bounds("region_bottom").top)
        assertTrue(top.contains(bounds("title").center))
        compose.onNodeWithTag("title").assertTextEquals(TITLE)
    }

    @Test
    fun aRendererThatPlacesBySlotKeepsTheBuiltInBar() {
        present(drawsThemeLayout = false)
        awaitControls()

        assertFalse(present().themeLayout.value.active)
        assertFalse(exists("region_bottom"))
        assertFalse(exists("title"))
        assertTrue(exists("control_bar"))
        assertTrue(bounds("play_pause").top >= bounds(SEEK).bottom - PIXEL)
    }

    private fun present(drawsThemeLayout: Boolean = true): LuxUi {
        ui?.let { return it }
        val created =
            compose.runOnUiThread {
                LuxUi(player, LuxUiLayout.Tv, false, drawsThemeLayout).also { it.send(LuxUiIntent.ShowControls) }
            }
        ui = created
        compose.setContent {
            val live = rememberLuxChromeState(created)
            val state = remember(live) { live.arranged(arrange) }
            Box(modifier = Modifier.widthIn(max = maxPlayerWidth).fillMaxSize().background(BACKDROP)) {
                LuxPlayerChrome(state, title = TITLE)
            }
        }
        compose.waitUntil(TIMEOUT_MILLIS) { compose.activity.hasWindowFocus() }
        compose.waitForIdle()
        return created
    }

    private fun LuxChromeState.arranged(rearrange: (LuxUiThemeLayout) -> LuxUiThemeLayout): LuxChromeState {
        val published = themeLayout
        return LuxChromeState(
            controls = controls,
            menu = menu,
            seekBar = seekBar,
            focus = focus,
            announcements = announcements,
            modes = modes,
            nowUs = nowUs,
            send = send,
            dispatchKey = dispatchKey,
            themeLayout = derivedStateOf { rearrange(published.value) },
        )
    }

    private fun seekBarInTheCentre(layout: LuxUiThemeLayout): LuxUiThemeLayout {
        val bar = layout.regions.flatMap { it.rows }.flatten().firstOrNull { SEEK in it.controls }
        if (bar == null) {
            return layout
        }
        val others =
            layout.regions.map { region ->
                region.copy(rows = region.rows.map { row -> row - bar }.filter { it.isNotEmpty() })
            }
        return layout.copy(regions = others + LuxUiLayoutRegion("centre", null, listOf(listOf(bar))))
    }

    private fun show(
        theme: String,
        layout: String,
    ): List<List<String>> {
        present()
        return select(theme, layout)
    }

    private fun select(
        theme: String,
        layout: String,
    ): List<List<String>> {
        val shown = present()
        compose.runOnUiThread {
            player.setSetting(LuxSettings.UI_THEME_ID, theme)
            shown.send(LuxUiIntent.ShowControls)
        }
        compose.waitUntil(TIMEOUT_MILLIS) { shown.themeLayout.value.name == layout }
        awaitControls()
        compose.waitUntil(TIMEOUT_MILLIS) { graphLines().flatten().all { exists(it) } }
        val lines = graphLines()
        assertEquals(compose.runOnUiThread { focusable(shown) }.sorted(), lines.flatten().sorted())
        return lines
    }

    private fun focusable(shown: LuxUi): List<String> =
        shown.controls.value.items.filter { it.visible && it.focusable }.map { it.name }

    private fun awaitControls() {
        val shown = present()
        compose.waitUntil(TIMEOUT_MILLIS) {
            assertNull(player.playbackState.value.error)
            shown.modes.value.chromeVisible &&
                shown.controls.value[SEEK]?.focusable == true &&
                shown.controls.value["play_pause"]?.focusable == true
        }
        compose.waitForIdle()
    }

    private fun graphLines(): List<List<String>> {
        val shown = present()
        return compose.runOnUiThread {
            val focusable = focusable(shown)
            val lines = mutableListOf<List<String>>()
            for (region in shown.themeLayout.value.regions) {
                for (row in region.rows) {
                    val placed = row.flatMap { it.controls }.filter { it in focusable }
                    if (SEEK in placed) {
                        lines.add(listOf(SEEK))
                    }
                    val others = placed.filter { it != SEEK }
                    if (others.isNotEmpty()) {
                        lines.add(others)
                    }
                }
            }
            lines
        }
    }

    private fun walk(lines: List<List<String>>) {
        focus(lines.first().first())
        for ((index, line) in lines.withIndex()) {
            assertEquals(line.first(), target())
            if (line != listOf(SEEK)) {
                for (name in line.drop(1)) {
                    assertEquals(name, press(KeyEvent.KEYCODE_DPAD_RIGHT))
                }
                assertEquals(line.last(), press(KeyEvent.KEYCODE_DPAD_RIGHT))
                for (name in line.dropLast(1).reversed()) {
                    assertEquals(name, press(KeyEvent.KEYCODE_DPAD_LEFT))
                }
                assertEquals(line.first(), press(KeyEvent.KEYCODE_DPAD_LEFT))
            }
            val below = lines.getOrNull(index + 1) ?: line
            assertEquals(below.first(), press(KeyEvent.KEYCODE_DPAD_DOWN))
        }
        for (line in lines.dropLast(1).reversed()) {
            assertEquals(line.first(), press(KeyEvent.KEYCODE_DPAD_UP))
        }
        assertEquals(lines.first().first(), press(KeyEvent.KEYCODE_DPAD_UP))
        compose.runOnIdle { assertTrue(present().modes.value.chromeVisible) }
    }

    private fun assertDrawnInGraphOrder(lines: List<List<String>>) {
        val wide = television()
        var floor = Float.NEGATIVE_INFINITY
        for (line in lines) {
            val boxes = line.map { bounds(it) }
            assertTrue("$line", boxes.all { it.top >= floor - PIXEL })
            if (wide) {
                for ((before, after) in boxes.zipWithNext()) {
                    assertTrue("$line", before.right <= after.left + PIXEL)
                    assertEquals("$line", before.center.y, after.center.y, PIXEL)
                }
            }
            floor = boxes.maxOf { it.bottom }
        }
    }

    private fun assertVisibleInRow(
        control: String,
        player: Rect,
        rowY: Float,
        targetWidth: Float,
    ) {
        val box = bounds(control)
        assertEquals(control, rowY, box.center.y, PIXEL)
        assertTrue(control, box.width >= targetWidth - PIXEL)
        assertTrue(control, box.left >= player.left - PIXEL && box.right <= player.right + PIXEL)
    }

    private fun focus(name: String) {
        val shown = present()
        val control = requireNotNull(shown.controls.value[name])
        compose.runOnUiThread { shown.send(LuxUiIntent.FocusControl, control.controlId) }
        compose.waitUntil(TIMEOUT_MILLIS) { target() == name }
    }

    private fun press(key: Int): String? {
        instrumentation.sendKeyDownUpSync(key)
        compose.waitForIdle()
        return target()
    }

    private fun target(): String? = present().focus.value.target

    private fun lowest(): Rect = if (exists("region_edge")) bounds("region_edge") else bounds("region_bottom")

    private fun exists(tag: String): Boolean =
        compose.onAllNodesWithTag(tag, useUnmergedTree = true).fetchSemanticsNodes().isNotEmpty()

    private fun bounds(tag: String): Rect =
        compose.onNodeWithTag(tag, useUnmergedTree = true).fetchSemanticsNode().boundsInRoot

    private fun television(): Boolean =
        instrumentation.targetContext.packageManager.hasSystemFeature(PackageManager.FEATURE_LEANBACK)

    private fun PixelMap.at(
        frame: Rect,
        x: Float,
        y: Float,
    ): Color =
        this[
            (x - frame.left).roundToInt().coerceIn(0, width - 1),
            (y - frame.top).roundToInt().coerceIn(0, height - 1),
        ]

    private fun near(
        expected: Color,
        actual: Color,
    ): Boolean {
        val wanted = expected.convert(ColorSpaces.Srgb)
        val drawn = actual.convert(ColorSpaces.Srgb)
        return listOf(wanted.red - drawn.red, wanted.green - drawn.green, wanted.blue - drawn.blue)
            .all { it in -SHADE..SHADE }
    }

    private fun assertShade(
        message: String,
        expected: Color,
        actual: Color,
    ) {
        assertTrue("$message: expected $expected but drew $actual", near(expected, actual))
    }
}
