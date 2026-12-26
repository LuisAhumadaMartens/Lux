package cat.lux.compose

import androidx.compose.animation.core.withInfiniteAnimationFrameNanos
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.State
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.ProgressBarRangeInfo
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.disabled
import androidx.compose.ui.semantics.progressBarRangeInfo
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.setProgress
import androidx.compose.ui.semantics.stateDescription
import cat.lux.LuxUiIntent
import cat.lux.core.LuxUiControl
import cat.lux.core.LuxUiMarkerOccupies
import cat.lux.core.LuxUiMarkerStyle
import cat.lux.core.LuxUiSeekBar

@Composable
internal fun rememberPlayheadClock(state: LuxChromeState): State<Long> {
    val clock = remember(state) { mutableLongStateOf(state.nowUs()) }
    val advancing by
        remember(state) {
            derivedStateOf {
                val bar = state.seekBar.value
                bar.playhead.rate != 0.0 && bar.scrub == null
            }
        }
    LaunchedEffect(state, advancing) {
        clock.longValue = state.nowUs()
        while (advancing) {
            withInfiniteAnimationFrameNanos { clock.longValue = state.nowUs() }
        }
    }
    return clock
}

internal fun LuxUiSeekBar.shownPositionUs(nowUs: Long): Long = scrub?.positionUs ?: positionUsAt(nowUs)

private fun LuxUiSeekBar.fractionOf(positionUs: Long): Float {
    val length = window.endUs - window.startUs
    if (length <= 0) {
        return 0f
    }
    return ((positionUs - window.startUs).toDouble() / length).toFloat().coerceIn(0f, 1f)
}

@Composable
internal fun LuxSeekSlider(
    state: LuxChromeState,
    style: LuxStyle,
    strings: LuxStrings,
    control: LuxUiControl,
    clock: State<Long>,
    mirrored: Boolean,
    focused: Boolean,
    modifier: Modifier = Modifier,
) {
    val valueText = control.valueText?.let { strings.text(it) }
    val label = strings.text(control.labelKey)
    val fraction by
        remember(state) {
            derivedStateOf {
                val bar = state.seekBar.value
                val seconds = bar.shownPositionUs(clock.value) / ACCESSIBILITY_STEP_US * ACCESSIBILITY_STEP_US
                bar.fractionOf(seconds)
            }
        }
    val shownFraction = fraction
    val enabled by rememberUpdatedState(control.enabled)
    Box(
        modifier =
            modifier
                .height(style.target)
                .testTag(control.name)
                .luxFocusRing(focused, style)
                .semantics(mergeDescendants = true) {
                    contentDescription = label
                    if (valueText != null) {
                        stateDescription = valueText
                    }
                    progressBarRangeInfo = ProgressBarRangeInfo(shownFraction, 0f..1f)
                    if (enabled) {
                        setProgress { target ->
                            state.send(LuxUiIntent.SeekToFraction, 0, target.toDouble())
                            true
                        }
                    } else {
                        disabled()
                    }
                }
                .pointerInput(state, mirrored) {
                    awaitEachGesture {
                        val down = awaitFirstDown()
                        if (!enabled) {
                            return@awaitEachGesture
                        }
                        down.consume()
                        state.send(LuxUiIntent.ScrubBegin, 0, pointerFraction(down.position.x, size.width, mirrored))
                        var released = false
                        try {
                            while (!released) {
                                val change =
                                    awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                                released = !change.pressed
                                if (!released) {
                                    state.send(
                                        LuxUiIntent.ScrubMove,
                                        0,
                                        pointerFraction(change.position.x, size.width, mirrored),
                                    )
                                }
                                change.consume()
                            }
                        } finally {
                            state.send(if (released) LuxUiIntent.ScrubEnd else LuxUiIntent.ScrubCancel, 0, 0.0)
                        }
                    }
                },
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val bar = state.seekBar.value
            val thickness = style.tight.toPx()
            drawSpan(0f, 1f, style.seekTrack, thickness, mirrored)
            for (span in bar.buffered) {
                drawSpan(bar.fractionOf(span.startUs), bar.fractionOf(span.endUs), style.seekBuffered, thickness, mirrored)
            }
            val played = bar.fractionOf(bar.shownPositionUs(clock.value))
            drawSpan(0f, played, style.seekPlayed, thickness, mirrored)
            for (marker in bar.adMarkers) {
                if (marker.style != LuxUiMarkerStyle.Highlight) {
                    continue
                }
                val start = bar.fractionOf(marker.startUs)
                val end =
                    if (marker.occupies == LuxUiMarkerOccupies.Range) {
                        bar.fractionOf(marker.startUs + marker.durationUs)
                    } else {
                        (start + thickness / size.width).coerceAtMost(1f)
                    }
                drawSpan(start, end, style.adMarker, thickness, mirrored)
            }
            if (control.enabled) {
                val x = if (mirrored) size.width * (1f - played) else size.width * played
                drawCircle(style.seekPlayed, radius = style.small.toPx(), center = Offset(x, center.y))
            }
        }
    }
}

@Composable
internal fun LuxVolumeSlider(
    state: LuxChromeState,
    style: LuxStyle,
    strings: LuxStrings,
    control: LuxUiControl,
    mirrored: Boolean,
    focused: Boolean,
    modifier: Modifier = Modifier,
) {
    val valueText = control.valueText?.let { strings.text(it) }
    val label = strings.text(control.labelKey)
    val level = (control.range?.now ?: 0.0).toFloat().coerceIn(0f, 1f)
    val enabled by rememberUpdatedState(control.enabled)
    Box(
        modifier =
            modifier
                .height(style.target)
                .testTag(control.name)
                .luxFocusRing(focused, style)
                .semantics(mergeDescendants = true) {
                    contentDescription = label
                    if (valueText != null) {
                        stateDescription = valueText
                    }
                    progressBarRangeInfo = ProgressBarRangeInfo(level, 0f..1f)
                    if (enabled) {
                        setProgress { target ->
                            state.send(LuxUiIntent.SetVolume, 0, target.toDouble())
                            true
                        }
                    } else {
                        disabled()
                    }
                }
                .pointerInput(state, mirrored) {
                    awaitEachGesture {
                        val down = awaitFirstDown()
                        if (!enabled) {
                            return@awaitEachGesture
                        }
                        var change = down
                        while (change.pressed) {
                            state.send(
                                LuxUiIntent.SetVolume,
                                0,
                                pointerFraction(change.position.x, size.width, mirrored),
                            )
                            change.consume()
                            change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                        }
                    }
                },
    ) {
        Canvas(modifier = Modifier.fillMaxSize()) {
            val thickness = style.tight.toPx()
            drawSpan(0f, 1f, style.seekTrack, thickness, mirrored)
            drawSpan(0f, level, style.seekPlayed, thickness, mirrored)
            val x = if (mirrored) size.width * (1f - level) else size.width * level
            drawCircle(style.seekPlayed, radius = style.small.toPx(), center = Offset(x, center.y))
        }
    }
}

internal fun Modifier.luxFocusRing(focused: Boolean, style: LuxStyle): Modifier =
    if (focused) {
        border(style.tight / 2, style.focusRing, RoundedCornerShape(style.buttonRadius))
    } else {
        this
    }

private fun pointerFraction(x: Float, width: Int, mirrored: Boolean): Double {
    val fraction = if (width > 0) (x / width).coerceIn(0f, 1f) else 0f
    return (if (mirrored) 1f - fraction else fraction).toDouble()
}

private fun DrawScope.drawSpan(from: Float, to: Float, color: Color, thickness: Float, mirrored: Boolean) {
    if (to <= from) {
        return
    }
    val left = if (mirrored) size.width * (1f - to) else size.width * from
    drawRoundRect(
        color = color,
        topLeft = Offset(left, (size.height - thickness) / 2f),
        size = Size(size.width * (to - from), thickness),
        cornerRadius = CornerRadius(thickness / 2f),
    )
}

private const val ACCESSIBILITY_STEP_US = 1_000_000L
