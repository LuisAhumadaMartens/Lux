package cat.lux.core

public enum class LuxUiLayoutItemKind(internal val wireName: String) {
    Progress("progress"),
    Spacer("spacer"),
    TimePrimary("time_primary"),
    TimeSecondary("time_secondary"),
    Title("title"),
    Slot("slot"),
}

public data class LuxUiLayoutItem(
    val kind: LuxUiLayoutItemKind,
    val grow: Boolean,
    val slot: String?,
    val controls: List<String>,
)

public data class LuxUiLayoutRegion(
    val name: String,
    val surface: String?,
    val rows: List<List<LuxUiLayoutItem>>,
)

public data class LuxUiThemeLayout(
    val version: Long,
    val active: Boolean,
    val name: String,
    val regions: List<LuxUiLayoutRegion>,
    val adBand: List<String>,
)
