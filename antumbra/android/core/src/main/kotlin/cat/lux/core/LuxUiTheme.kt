package cat.lux.core

import cat.lux.LuxUiGamut

public class LuxUiThemeColor(
    public val space: LuxUiGamut,
    public val red: Double,
    public val green: Double,
    public val blue: Double,
    public val alpha: Double,
)

public class LuxUiThemeTokens(
    public val version: Long,
    public val colors: Map<String, LuxUiThemeColor>,
    public val numbers: Map<String, Double>,
)
