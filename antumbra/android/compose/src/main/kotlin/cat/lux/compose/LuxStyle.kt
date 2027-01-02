package cat.lux.compose

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.colorspace.ColorSpaces
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import cat.lux.LuxUiGamut
import cat.lux.LuxUiLayout
import cat.lux.core.LuxUiThemeColor
import cat.lux.core.LuxUiThemeTokens
import cat.lux.designtokens.ColorSpace
import cat.lux.designtokens.Density
import cat.lux.designtokens.Overrides
import cat.lux.designtokens.ThemeTokenId
import cat.lux.designtokens.Tokens
import androidx.compose.ui.unit.Density as ComposeDensity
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

internal fun LuxUiThemeColor.toCompose(): Color =
    Color(
        red = red.toFloat(),
        green = green.toFloat(),
        blue = blue.toFloat(),
        alpha = alpha.toFloat(),
        colorSpace =
            when (space) {
                LuxUiGamut.Srgb -> ColorSpaces.Srgb
                LuxUiGamut.DisplayP3 -> ColorSpaces.DisplayP3
                LuxUiGamut.Rec2020 -> ColorSpaces.Bt2020
            },
    )

internal class LuxStyle(
    tokens: Tokens,
    private val density: ComposeDensity,
    private val theme: LuxUiThemeTokens? = null,
) {
    val target =
        layoutSize(ThemeTokenId.TargetMinimum, tokens.lux_token_target_sminimum, MENU_MAXIMUM_TARGETS)
    val tight = layoutSize(ThemeTokenId.SpacingTight, tokens.lux_token_spacing_stight, multiplier = 2)
    val small = layoutSize(ThemeTokenId.SpacingSmall, tokens.lux_token_spacing_ssmall, multiplier = 2)
    val medium = layoutSize(ThemeTokenId.SpacingMedium, tokens.lux_token_spacing_smedium, multiplier = 2)
    val buttonRadius = layoutSize(ThemeTokenId.PlayerButtonRadius, tokens.lux_token_player_sbutton_sradius)
    val panelRadius = layoutSize(ThemeTokenId.RadiusMedium, tokens.lux_token_radius_smedium)

    val scrim = color(ThemeTokenId.ColorSurfaceScrim, tokens.lux_token_color_ssurface_sscrim)
    val panel = color(ThemeTokenId.ColorSurfaceOverlay, tokens.lux_token_color_ssurface_soverlay)
    val buttonBackground = color(ThemeTokenId.PlayerButtonBackground, tokens.lux_token_player_sbutton_sbackground)
    val buttonBackgroundPressed = color(ThemeTokenId.PlayerButtonBackgroundPressed, tokens.lux_token_player_sbutton_sbackground_spressed)
    val buttonBackgroundFocused = color(ThemeTokenId.PlayerButtonBackgroundFocus, tokens.lux_token_player_sbutton_sbackground_sfocus)
    val buttonBackgroundDisabled = color(ThemeTokenId.PlayerButtonBackgroundDisabled, tokens.lux_token_player_sbutton_sbackground_sdisabled)
    val buttonForeground = color(ThemeTokenId.PlayerButtonForeground, tokens.lux_token_player_sbutton_sforeground)
    val buttonForegroundPressed = color(ThemeTokenId.PlayerButtonForegroundPressed, tokens.lux_token_player_sbutton_sforeground_spressed)
    val buttonForegroundFocused = color(ThemeTokenId.PlayerButtonForegroundFocus, tokens.lux_token_player_sbutton_sforeground_sfocus)
    val buttonForegroundDisabled = color(ThemeTokenId.PlayerButtonForegroundDisabled, tokens.lux_token_player_sbutton_sforeground_sdisabled)
    val focusRing = color(ThemeTokenId.PlayerFocusRing, tokens.lux_token_player_sfocus_sring)
    val seekTrack = color(ThemeTokenId.PlayerSeekbarTrack, tokens.lux_token_player_sseekbar_strack)
    val seekPlayed = color(ThemeTokenId.PlayerSeekbarPlayed, tokens.lux_token_player_sseekbar_splayed)
    val seekBuffered = color(ThemeTokenId.ColorControlDisabled, tokens.lux_token_color_scontrol_sdisabled)
    val adMarker = color(ThemeTokenId.PlayerAd_chromeBadgeBackground, tokens.lux_token_player_sad_uchrome_sbadge_sbackground)

    val body =
        TextStyle(
            color = color(ThemeTokenId.ColorTextPrimary, tokens.lux_token_color_stext_sprimary),
            fontSize = fontSize(ThemeTokenId.TypographyFont_sizeBody, tokens.lux_token_typography_sfont_usize_sbody),
        )
    val caption =
        TextStyle(
            color = color(ThemeTokenId.ColorTextSecondary, tokens.lux_token_color_stext_ssecondary),
            fontSize =
                fontSize(ThemeTokenId.TypographyFont_sizeCaption, tokens.lux_token_typography_sfont_usize_scaption),
        )
    val title =
        TextStyle(
            color = color(ThemeTokenId.ColorTextPrimary, tokens.lux_token_color_stext_sprimary),
            fontSize = fontSize(ThemeTokenId.TypographyFont_sizeTitle, tokens.lux_token_typography_sfont_usize_stitle),
            fontWeight =
                FontWeight(
                    number(ThemeTokenId.TypographyFont_weightBold, tokens.lux_token_typography_sfont_uweight_sbold)
                        .toInt()
                        .coerceIn(1, 1000),
                ),
        )

    val motionMillis =
        number(ThemeTokenId.MotionDurationShort, tokens.lux_token_motion_sduration_sshort).toInt()
    val spinnerMillis =
        number(ThemeTokenId.MotionDurationLong, tokens.lux_token_motion_sduration_slong).toInt() *
            SPINNER_TURN_IN_LONG_DURATIONS

    private fun color(
        id: ThemeTokenId,
        fallback: TokenColor,
    ): Color = theme?.colors?.get(id.id)?.toCompose() ?: fallback.toCompose()

    private fun layoutSize(
        id: ThemeTokenId,
        fallback: Double,
        multiplier: Int = 1,
    ) = dimension(id, fallback) { with(density) { (it.dp * multiplier).toPx() } }.dp

    private fun fontSize(
        id: ThemeTokenId,
        fallback: Double,
    ) = dimension(id, fallback) { with(density) { it.sp.toPx() } }.sp

    private fun dimension(
        id: ThemeTokenId,
        fallback: Double,
        pixels: (Float) -> Float,
    ): Float {
        val value = theme?.numbers?.get(id.id)?.toFloat() ?: return fallback.toFloat()
        return value.takeIf { it.isFinite() && it >= 0f && pixels(it) <= MAX_PACKED_DIMENSION_PX }
            ?: fallback.toFloat()
    }

    private fun number(
        id: ThemeTokenId,
        fallback: Double,
    ): Double = theme?.numbers?.get(id.id) ?: fallback

    private companion object {
        private const val MAX_PACKED_DIMENSION_PX = 8190f
        private const val SPINNER_TURN_IN_LONG_DURATIONS = 3
    }
}
