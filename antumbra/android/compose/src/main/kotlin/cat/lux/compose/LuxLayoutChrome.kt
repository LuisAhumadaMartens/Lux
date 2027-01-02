package cat.lux.compose

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.layout.Placeable
import androidx.compose.ui.layout.layoutId
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.Dp
import cat.lux.LuxUiLayout
import cat.lux.core.LuxUiControl
import cat.lux.core.LuxUiLayoutItem
import cat.lux.core.LuxUiLayoutItemKind
import cat.lux.core.LuxUiLayoutRegion
import cat.lux.core.LuxUiModes
import cat.lux.core.LuxUiThemeLayout

internal const val LUX_REGION_TOP = "top"
internal const val LUX_REGION_CENTRE = "centre"
internal const val LUX_REGION_BOTTOM = "bottom"
internal const val LUX_REGION_EDGE = "edge"
internal const val LUX_LAYOUT_FILL = -1

private const val PROGRESS_TARGETS = 3

private val GROWING_SPACER =
    LuxUiLayoutItem(kind = LuxUiLayoutItemKind.Spacer, grow = true, slot = null, controls = emptyList())

private class LuxLayoutCell(
    val grows: Boolean = false,
    val time: Boolean = false,
    val minimum: Dp? = null,
)

private val FIXED_CELL = LuxLayoutCell()
private val TIME_CELL = LuxLayoutCell(time = true)
private val GROWING_CELL = LuxLayoutCell(grows = true)

internal fun luxInactiveLayout(): LuxUiThemeLayout =
    LuxUiThemeLayout(version = 0, active = false, name = "", regions = emptyList(), adBand = emptyList())

internal fun LuxUiThemeLayout.region(name: String): LuxUiLayoutRegion? =
    regions.firstOrNull { it.name == name && it.rows.isNotEmpty() }

internal fun luxLayoutLines(
    row: List<LuxUiLayoutItem>,
    television: Boolean,
): List<List<LuxUiLayoutItem>> {
    val progress = row.filter { it.kind == LuxUiLayoutItemKind.Progress }
    if (!television || progress.isEmpty() || progress.size == row.size) {
        return listOf(row)
    }
    return listOf(progress, row.map { if (it.kind == LuxUiLayoutItemKind.Progress) GROWING_SPACER else it })
}

internal fun luxLayoutShowsTime(
    layout: LuxUiThemeLayout,
    kind: LuxUiLayoutItemKind,
): Boolean =
    kind == LuxUiLayoutItemKind.TimePrimary ||
        layout.regions.none { region ->
            region.rows.any { row -> row.any { it.kind == LuxUiLayoutItemKind.TimePrimary } }
        }

internal fun luxLayoutControls(
    controls: List<LuxUiControl>,
    layout: LuxUiLayout,
): Map<String, LuxUiControl> =
    controls
        .filter { it.visible && !(layout == LuxUiLayout.Mobile && it.name == VOLUME) }
        .associateBy { it.name }

internal fun luxLayoutDrawnLines(
    region: LuxUiLayoutRegion,
    layout: LuxUiThemeLayout,
    controls: Map<String, LuxUiControl>,
    television: Boolean,
    showsTime: Boolean,
    titled: Boolean,
): List<List<LuxUiLayoutItem>> =
    region.rows
        .flatMap { luxLayoutLines(it, television) }
        .filter { line ->
            line.any { item ->
                when (item.kind) {
                    LuxUiLayoutItemKind.Slot, LuxUiLayoutItemKind.Progress -> item.controls.any { it in controls }
                    LuxUiLayoutItemKind.TimePrimary, LuxUiLayoutItemKind.TimeSecondary ->
                        showsTime && luxLayoutShowsTime(layout, item.kind)
                    LuxUiLayoutItemKind.Title -> titled
                    LuxUiLayoutItemKind.Spacer -> false
                }
            }
        }

internal fun luxLayoutBreaks(
    widths: List<Int>,
    times: List<Boolean>,
    lifts: List<Boolean>,
    gap: Int,
    limit: Int,
): List<List<Int>> {
    val all = widths.indices.toList()
    if (luxLayoutSpan(all, widths, gap) <= limit) {
        return listOf(all)
    }
    val lifted = all.filter { lifts[it] }
    val shares = lifted.isNotEmpty() && lifted.size < all.size
    val above = if (shares) lifted.map { listOf(it) } else emptyList()
    val rest = if (shares) all.map { if (lifts[it]) LUX_LAYOUT_FILL else it } else all
    if (luxLayoutSpan(rest, widths, gap) <= limit) {
        return above + listOf(rest)
    }
    val (time, others) = rest.partition { it != LUX_LAYOUT_FILL && times[it] }
    val split =
        time.isNotEmpty() &&
            others.isNotEmpty() &&
            luxLayoutSpan(time, widths, gap) <= limit &&
            luxLayoutSpan(others, widths, gap) <= limit
    if (split) {
        return above + listOf(time, others)
    }
    val lines = mutableListOf(mutableListOf<Int>())
    for (cell in rest) {
        if (lines.last().isNotEmpty() && luxLayoutSpan(lines.last() + cell, widths, gap) > limit) {
            lines.add(mutableListOf())
        }
        lines.last().add(cell)
    }
    return above + lines
}

private fun luxLayoutSpan(
    cells: List<Int>,
    widths: List<Int>,
    gap: Int,
): Long {
    var span = gap.toLong() * (cells.size - 1)
    for (cell in cells) {
        if (cell != LUX_LAYOUT_FILL) {
            span += widths[cell]
        }
    }
    return span
}

@Composable
internal fun LuxLayoutOverlay(
    state: LuxChromeState,
    style: LuxStyle,
    strings: LuxStrings,
    modes: LuxUiModes,
    region: LuxUiLayoutRegion,
    keyboardNavigation: Boolean,
    title: String?,
    modifier: Modifier = Modifier,
) {
    AnimatedVisibility(
        visible = modes.chromeVisible,
        modifier = modifier,
        enter = fadeIn(tween(style.motionMillis)),
        exit = fadeOut(tween(style.motionMillis)),
    ) {
        LuxLayoutRegion(state, style, strings, modes, region, keyboardNavigation, title)
    }
}

@Composable
internal fun LuxLayoutBar(
    state: LuxChromeState,
    style: LuxStyle,
    strings: LuxStrings,
    modes: LuxUiModes,
    layout: LuxUiThemeLayout,
    keyboardNavigation: Boolean,
    title: String?,
) {
    Column(modifier = Modifier.fillMaxWidth().testTag("control_bar")) {
        layout.region(LUX_REGION_BOTTOM)?.let { region ->
            LuxLayoutRegion(state, style, strings, modes, region, keyboardNavigation, title)
        }
        layout.region(LUX_REGION_EDGE)?.let { region ->
            LuxLayoutRegion(state, style, strings, modes, region, keyboardNavigation, title)
        }
    }
}

@Composable
private fun LuxLayoutRegion(
    state: LuxChromeState,
    style: LuxStyle,
    strings: LuxStrings,
    modes: LuxUiModes,
    region: LuxUiLayoutRegion,
    keyboardNavigation: Boolean,
    title: String?,
) {
    val layout = state.themeLayout.value
    val controls = luxLayoutControls(state.controls.value.items, modes.layout)
    val showsTime = !modes.ad.active && SEEK_BAR in controls
    val television = modes.layout == LuxUiLayout.Tv
    val lines =
        luxLayoutDrawnLines(region, layout, controls, television, showsTime, title != null)
    if (lines.isEmpty()) {
        return
    }
    val target = if (keyboardNavigation && !state.menu.value.open) state.focus.value.target else null
    val clock = rememberPlayheadClock(state)
    val mirrored = modes.controlBarRightToLeft
    val fills = region.name != LUX_REGION_CENTRE
    val span = if (fills) Modifier.fillMaxWidth() else Modifier
    val surface = if (region.surface == null) Modifier else Modifier.background(style.scrim)
    val inset =
        if (region.name == LUX_REGION_EDGE) {
            Modifier
        } else {
            Modifier.padding(horizontal = style.medium, vertical = style.small)
        }
    Column(
        modifier =
            span
                .testTag("region_${region.name}")
                .captionObstacle()
                .then(surface)
                .pointerInput(Unit) { detectTapGestures {} }
                .then(inset),
        verticalArrangement = Arrangement.spacedBy(style.tight),
        horizontalAlignment = if (fills) Alignment.Start else Alignment.CenterHorizontally,
    ) {
        CompositionLocalProvider(LocalLayoutDirection provides direction(mirrored)) {
            for (line in lines) {
                val seeks =
                    line.any { item ->
                        item.kind == LuxUiLayoutItemKind.Progress && item.controls.any { it in controls }
                    }
                val scrolls = television && !seeks
                val content: @Composable (Int?) -> Unit = { viewport ->
                    for (item in line) {
                        LuxLayoutItem(
                            state = state,
                            style = style,
                            strings = strings,
                            item = item,
                            controls = controls,
                            clock = clock,
                            mirrored = mirrored,
                            target = target,
                            viewport = viewport,
                            showsTime = showsTime && luxLayoutShowsTime(layout, item.kind),
                            title = title,
                            shared = line.size > 1,
                        )
                    }
                }
                if (scrolls) {
                    BoxWithConstraints {
                        val viewport = constraints.maxWidth
                        val scroll =
                            if (constraints.hasBoundedWidth) {
                                Modifier.horizontalScroll(rememberScrollState())
                            } else {
                                Modifier
                            }
                        LuxLayoutLine(style.tight, fills, scroll, viewport) { content(viewport) }
                    }
                } else {
                    LuxLayoutLine(spacing = style.tight, fills = fills || seeks) { content(null) }
                }
            }
        }
    }
}

@Composable
private fun LuxLayoutLine(
    spacing: Dp,
    fills: Boolean,
    modifier: Modifier = Modifier,
    viewport: Int? = null,
    content: @Composable () -> Unit,
) {
    Layout(content = content, modifier = modifier) { measurables, constraints ->
        val gap = spacing.roundToPx()
        val limit = viewport ?: constraints.maxWidth
        val stretches = fills && limit != Constraints.Infinity
        val loose = Constraints(maxWidth = limit, maxHeight = constraints.maxHeight)
        val cells = measurables.map { it.layoutId as? LuxLayoutCell ?: FIXED_CELL }
        val placeables =
            Array<Placeable?>(measurables.size) { index ->
                if (cells[index].grows) null else measurables[index].measure(loose)
            }
        val minimums =
            List(measurables.size) { index ->
                placeables[index]?.width ?: (cells[index].minimum?.roundToPx() ?: 0)
            }
        val lines =
            if (viewport != null) {
                listOf(measurables.indices.toList())
            } else {
                luxLayoutBreaks(minimums, cells.map { it.time }, cells.map { it.minimum != null }, gap, limit)
            }.filter { it.isNotEmpty() }
        val heights = IntArray(lines.size)
        val shares = IntArray(lines.size)
        var widest = 0
        lines.forEachIndexed { row, line ->
            val used = line.sumOf { if (it == LUX_LAYOUT_FILL) 0 else minimums[it] } + gap * (line.size - 1)
            val growing = line.count { it == LUX_LAYOUT_FILL || cells[it].grows }
            val share = if (stretches && growing > 0) (limit - used).coerceAtLeast(0) / growing else 0
            shares[row] = share
            var width = gap * (line.size - 1)
            for (cell in line) {
                if (cell == LUX_LAYOUT_FILL) {
                    width += share
                    continue
                }
                val placed =
                    placeables[cell]
                        ?: measurables[cell].measure(
                            Constraints(
                                minWidth = minimums[cell] + share,
                                maxWidth = minimums[cell] + share,
                                maxHeight = constraints.maxHeight,
                            ),
                        )
                placeables[cell] = placed
                heights[row] = maxOf(heights[row], placed.height)
                width += placed.width
            }
            widest = maxOf(widest, width)
        }
        val width = maxOf(widest, if (stretches) limit else 0).coerceIn(constraints.minWidth, constraints.maxWidth)
        val height = heights.sum() + gap * (lines.size - 1).coerceAtLeast(0)
        layout(width, height.coerceIn(constraints.minHeight, constraints.maxHeight)) {
            var top = 0
            lines.forEachIndexed { row, line ->
                var start = 0
                for (cell in line) {
                    if (cell == LUX_LAYOUT_FILL) {
                        start += shares[row] + gap
                        continue
                    }
                    val placed = placeables[cell] ?: continue
                    placed.placeRelative(start, top + (heights[row] - placed.height) / 2)
                    start += placed.width + gap
                }
                top += heights[row] + gap
            }
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun LuxLayoutItem(
    state: LuxChromeState,
    style: LuxStyle,
    strings: LuxStrings,
    item: LuxUiLayoutItem,
    controls: Map<String, LuxUiControl>,
    clock: State<Long>,
    mirrored: Boolean,
    target: String?,
    viewport: Int?,
    showsTime: Boolean,
    title: String?,
    shared: Boolean,
) {
    val placed = item.controls.mapNotNull { controls[it] }
    when (item.kind) {
        LuxUiLayoutItemKind.Slot -> {
            for (control in placed) {
                val focused = target == control.name
                val reveal =
                    if (viewport != null) {
                        val requester = remember { BringIntoViewRequester() }
                        if (focused) {
                            LaunchedEffect(requester, control.name, viewport) {
                                requester.bringIntoView()
                            }
                        }
                        Modifier.bringIntoViewRequester(requester)
                    } else {
                        Modifier
                    }
                Box(modifier = Modifier.layoutId(FIXED_CELL).then(reveal)) {
                    LuxBarControl(state, style, strings, control, mirrored, focused)
                }
            }
            if (item.grow) {
                Spacer(modifier = Modifier.layoutId(GROWING_CELL))
            }
        }
        LuxUiLayoutItemKind.Progress ->
            for (control in placed) {
                val cell =
                    remember(shared, style) {
                        if (shared) {
                            LuxLayoutCell(grows = true, minimum = style.target * PROGRESS_TARGETS)
                        } else {
                            GROWING_CELL
                        }
                    }
                Box(modifier = Modifier.layoutId(cell), propagateMinConstraints = true) {
                    LuxSeekSlider(
                        state = state,
                        style = style,
                        strings = strings,
                        control = control,
                        clock = clock,
                        mirrored = mirrored,
                        focused = target == control.name,
                        modifier = Modifier.fillMaxWidth(),
                    )
                }
            }
        LuxUiLayoutItemKind.Spacer ->
            if (item.grow) {
                Spacer(modifier = Modifier.layoutId(GROWING_CELL))
            } else {
                Spacer(modifier = Modifier.layoutId(FIXED_CELL).width(style.small))
            }
        LuxUiLayoutItemKind.TimePrimary, LuxUiLayoutItemKind.TimeSecondary ->
            if (showsTime) {
                Box(modifier = Modifier.layoutId(TIME_CELL)) {
                    LuxTimeText(state, style, strings, clock)
                }
            }
        LuxUiLayoutItemKind.Title ->
            if (title != null) {
                BasicText(
                    text = title,
                    style = style.title,
                    modifier = Modifier.layoutId(FIXED_CELL).testTag("title"),
                    overflow = TextOverflow.Ellipsis,
                    maxLines = 1,
                )
            }
    }
}
