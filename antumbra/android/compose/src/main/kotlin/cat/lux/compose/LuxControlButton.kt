package cat.lux.compose

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.collapse
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.expand
import androidx.compose.ui.semantics.semantics
import cat.lux.LuxUiIntent
import cat.lux.core.LuxUiControl

internal val LocalLuxRecompositionProbe = staticCompositionLocalOf<((String) -> Unit)?> { null }

private val LABELLED_CONTROLS = setOf("live", "skip_ad", "ad_learn_more")

@Composable
internal fun LuxControlButton(
    state: LuxChromeState,
    style: LuxStyle,
    strings: LuxStrings,
    control: LuxUiControl,
    focused: Boolean,
    modifier: Modifier = Modifier,
) {
    LocalLuxRecompositionProbe.current?.let { probe -> SideEffect { probe(control.name) } }
    val label = if (strings.has(control.labelKey)) strings.text(control.labelKey) else control.name
    val interaction = remember { MutableInteractionSource() }
    val held by interaction.collectIsPressedAsState()
    val background =
        when {
            !control.enabled -> style.buttonBackgroundDisabled
            held -> style.buttonBackgroundPressed
            focused -> style.buttonBackgroundFocused
            else -> style.buttonBackground
        }
    val foreground =
        when {
            !control.enabled -> style.buttonForegroundDisabled
            held -> style.buttonForegroundPressed
            focused -> style.buttonForegroundFocused
            else -> style.buttonForeground
        }
    val activate = { state.send(LuxUiIntent.Activate, control.controlId, 0.0) }
    val toggled = control.pressed
    val action =
        if (toggled != null) {
            Modifier.toggleable(
                value = toggled,
                interactionSource = interaction,
                indication = null,
                enabled = control.enabled,
                role = Role.Button,
                onValueChange = { activate() },
            )
        } else {
            Modifier.clickable(
                interactionSource = interaction,
                indication = null,
                enabled = control.enabled,
                role = Role.Button,
                onClick = activate,
            )
        }
    val icon = strings.icon(control.iconToken)
    val showLabel = icon == null || control.name in LABELLED_CONTROLS
    Row(
        modifier =
            modifier
                .defaultMinSize(minWidth = style.target, minHeight = style.target)
                .testTag(control.name)
                .clip(RoundedCornerShape(style.buttonRadius))
                .background(background)
                .luxFocusRing(focused, style)
                .focusProperties { canFocus = false }
                .then(action)
                .semantics(mergeDescendants = true) {
                    if (!showLabel) {
                        contentDescription = label
                    }
                    val expanded = control.expanded
                    if (expanded != null && control.enabled) {
                        val flip = {
                            activate()
                            true
                        }
                        if (expanded) {
                            collapse(action = flip)
                        } else {
                            expand(action = flip)
                        }
                    }
                }
                .padding(style.tight),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(style.tight, Alignment.CenterHorizontally),
    ) {
        if (icon != null) {
            Image(
                painter = painterResource(icon),
                contentDescription = null,
                modifier = Modifier.size(style.target / 2),
                colorFilter = ColorFilter.tint(foreground),
            )
        }
        if (showLabel) {
            BasicText(text = label, style = style.body.copy(color = foreground), maxLines = 1)
        }
    }
}
