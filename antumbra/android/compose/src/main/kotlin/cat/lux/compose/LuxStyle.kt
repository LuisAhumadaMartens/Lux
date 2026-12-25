package cat.lux.compose

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.colorspace.ColorSpaces
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import cat.lux.LuxUiLayout
import cat.lux.designtokens.ColorSpace
import cat.lux.designtokens.Density
import cat.lux.designtokens.Overrides
import cat.lux.designtokens.Tokens
import cat.lux.designtokens.Color as TokenColor
import cat.lux.designtokens.Context as TokenContext

public fun luxTokens(
    layout: LuxUiLayout,
    overrides: Overrides = Overrides(),
): Tokens {
    val density =
        when (layout) {
            LuxUiLayout.Desktop -> Density.DESKTOP
            LuxUiLayout.Mobile -> Density.PHONE
            LuxUiLayout.Tv -> Density.TV
        }
    return Tokens(TokenContext(density = density), overrides)
}

internal fun TokenColor.toCompose(): Color =
    Color(
        red = components.red.toFloat(),
        green = components.green.toFloat(),
        blue = components.blue.toFloat(),
        alpha = alpha.toFloat(),
        colorSpace =
            when (colorSpace) {
                ColorSpace.SRGB -> ColorSpaces.Srgb
                ColorSpace.DISPLAY_P3 -> ColorSpaces.DisplayP3
                ColorSpace.REC2020 -> ColorSpaces.Bt2020
            },
    )

internal class LuxStyle(tokens: Tokens) {
    val target = tokens.lux_token_target_sminimum.dp
    val tight = tokens.lux_token_spacing_stight.dp
    val small = tokens.lux_token_spacing_ssmall.dp
    val medium = tokens.lux_token_spacing_smedium.dp
    val buttonRadius = tokens.lux_token_player_sbutton_sradius.dp
    val panelRadius = tokens.lux_token_radius_smedium.dp

    val scrim = tokens.lux_token_color_ssurface_sscrim.toCompose()
    val panel = tokens.lux_token_color_ssurface_soverlay.toCompose()
    val buttonBackground = tokens.lux_token_player_sbutton_sbackground.toCompose()
    val buttonBackgroundPressed = tokens.lux_token_player_sbutton_sbackground_spressed.toCompose()
    val buttonBackgroundFocused = tokens.lux_token_player_sbutton_sbackground_sfocus.toCompose()
    val buttonBackgroundDisabled = tokens.lux_token_player_sbutton_sbackground_sdisabled.toCompose()
    val buttonForeground = tokens.lux_token_player_sbutton_sforeground.toCompose()
    val buttonForegroundPressed = tokens.lux_token_player_sbutton_sforeground_spressed.toCompose()
    val buttonForegroundFocused = tokens.lux_token_player_sbutton_sforeground_sfocus.toCompose()
    val buttonForegroundDisabled = tokens.lux_token_player_sbutton_sforeground_sdisabled.toCompose()
    val focusRing = tokens.lux_token_player_sfocus_sring.toCompose()
    val seekTrack = tokens.lux_token_player_sseekbar_strack.toCompose()
    val seekPlayed = tokens.lux_token_player_sseekbar_splayed.toCompose()
    val seekBuffered = tokens.lux_token_color_scontrol_sdisabled.toCompose()
    val adMarker = tokens.lux_token_player_sad_uchrome_sbadge_sbackground.toCompose()

    val body =
        TextStyle(
            color = tokens.lux_token_color_stext_sprimary.toCompose(),
            fontSize = tokens.lux_token_typography_sfont_usize_sbody.sp,
        )
    val caption =
        TextStyle(
            color = tokens.lux_token_color_stext_ssecondary.toCompose(),
            fontSize = tokens.lux_token_typography_sfont_usize_scaption.sp,
        )
    val title =
        TextStyle(
            color = tokens.lux_token_color_stext_sprimary.toCompose(),
            fontSize = tokens.lux_token_typography_sfont_usize_stitle.sp,
            fontWeight = FontWeight(tokens.lux_token_typography_sfont_uweight_sbold.toInt()),
        )

    val motionMillis = tokens.lux_token_motion_sduration_sshort.toInt()
    val spinnerMillis = tokens.lux_token_motion_sduration_slong.toInt() * SPINNER_TURN_IN_LONG_DURATIONS

    private companion object {
        private const val SPINNER_TURN_IN_LONG_DURATIONS = 3
    }
}
