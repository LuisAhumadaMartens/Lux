package cat.lux.core

import cat.lux.LuxUiLayout
import cat.lux.LuxUiPresentation
import cat.lux.LuxUiSlot

public enum class LuxUiControlKind(internal val wireName: String) {
    Button("button"),
    ToggleButton("toggle_button"),
    Slider("slider"),
    MenuButton("menu_button"),
    Custom("custom"),
}

public enum class LuxUiRole(internal val wireName: String) {
    Button("button"),
    Slider("slider"),
    Menu("menu"),
    MenuItem("menuitem"),
    MenuItemRadio("menuitemradio"),
    MenuItemCheckbox("menuitemcheckbox"),
}

public enum class LuxUiMenuNodeKind(internal val wireName: String) {
    Submenu("submenu"),
    Choice("choice"),
    Toggle("toggle"),
}

public enum class LuxUiMarkerOccupies(internal val wireName: String) {
    Point("point"),
    Range("range"),
}

public enum class LuxUiMarkerStyle(internal val wireName: String) {
    Highlight("highlight"),
    Primary("primary"),
}

public enum class LuxUiPoliteness(internal val wireName: String) {
    Polite("polite"),
    Assertive("assertive"),
}

public enum class LuxUiPhase(internal val wireName: String) {
    Idle("idle"),
    Loading("loading"),
    Playing("playing"),
    Paused("paused"),
    Buffering("buffering"),
    Ended("ended"),
    Error("error"),
}

public enum class LuxUiAdOwner(internal val wireName: String) {
    Ui("ui"),
    Provider("provider"),
}

public enum class LuxUiSkip(internal val wireName: String) {
    NotSkippable("not_skippable"),
    Waiting("waiting"),
    Available("available"),
}

public enum class LuxUiAdState(internal val wireName: String) {
    Loading("loading"),
    Playing("playing"),
    Paused("paused"),
    Buffering("buffering"),
}

public enum class LuxUiSeverity(internal val wireName: String) {
    Recoverable("recoverable"),
    Degraded("degraded"),
    Fatal("fatal"),
}

public enum class LuxUiVideoFit(internal val wireName: String) {
    Contain("contain"),
    Cover("cover"),
    Stretch("stretch"),
}

public enum class LuxUiVideoFillMode(internal val wireName: String) {
    Solid("solid"),
    Ambient("ambient"),
}

public data class LuxUiText(val key: String, val args: Map<String, Any>)

public data class LuxUiRange(val minimum: Double, val maximum: Double, val now: Double)

public data class LuxUiControl(
    val controlId: Int,
    val name: String,
    val kind: LuxUiControlKind,
    val role: LuxUiRole,
    val slot: LuxUiSlot,
    val visible: Boolean,
    val enabled: Boolean,
    val focusable: Boolean,
    val pressed: Boolean?,
    val expanded: Boolean?,
    val labelKey: String,
    val iconToken: String,
    val range: LuxUiRange?,
    val valueText: LuxUiText?,
)

public data class LuxUiControls(val version: Long, val items: List<LuxUiControl>) {
    public operator fun get(name: String): LuxUiControl? = items.firstOrNull { it.name == name }
}

public data class LuxUiMenuVideo(
    val width: Int,
    val height: Int,
    val frameRate: Double,
    val codec: String,
    val range: String,
    val bitrateBitsPerSecond: Long,
)

public data class LuxUiMenuNode(
    val id: String,
    val labelKey: String,
    val labelArgs: Map<String, Any>,
    val kind: LuxUiMenuNodeKind,
    val selected: Boolean,
    val children: List<LuxUiMenuNode>,
    val video: LuxUiMenuVideo? = null,
)

public data class LuxUiMenu(
    val version: Long,
    val open: Boolean,
    val path: List<Int>,
    val highlighted: Int,
    val root: LuxUiMenuNode?,
    val plugin: Boolean,
) {
    public constructor(
        version: Long,
        open: Boolean,
        path: List<Int>,
        highlighted: Int,
        root: LuxUiMenuNode?,
    ) : this(version, open, path, highlighted, root, plugin = false)

    public fun copy(
        version: Long = this.version,
        open: Boolean = this.open,
        path: List<Int> = this.path,
        highlighted: Int = this.highlighted,
        root: LuxUiMenuNode? = this.root,
    ): LuxUiMenu = LuxUiMenu(version, open, path, highlighted, root, plugin)
}

public data class LuxUiPlayhead(val positionUs: Long, val rate: Double, val anchorUs: Long)

public data class LuxUiSpan(val startUs: Long, val endUs: Long)

public data class LuxUiAdMarker(
    val startUs: Long,
    val durationUs: Long,
    val occupies: LuxUiMarkerOccupies,
    val style: LuxUiMarkerStyle,
    val played: Boolean,
)

public data class LuxUiScrub(val fraction: Double, val positionUs: Long)

public data class LuxUiChapter(val startUs: Long, val endUs: Long, val title: String)

public data class LuxUiAdPlayback(val positionUs: Long, val rate: Double, val anchorUs: Long, val durationUs: Long?)

public data class LuxUiSeekBar(
    val version: Long,
    val playhead: LuxUiPlayhead,
    val durationUs: Long,
    val durationKnown: Boolean,
    val live: Boolean,
    val atLiveEdge: Boolean,
    val window: LuxUiSpan,
    val buffered: List<LuxUiSpan>,
    val adMarkers: List<LuxUiAdMarker>,
    val scrub: LuxUiScrub?,
    val chapters: List<LuxUiChapter>,
    val ad: LuxUiAdPlayback?,
) {
    internal var liveOffsetUs: Long? = null

    public constructor(
        version: Long,
        playhead: LuxUiPlayhead,
        durationUs: Long,
        durationKnown: Boolean,
        live: Boolean,
        atLiveEdge: Boolean,
        window: LuxUiSpan,
        buffered: List<LuxUiSpan>,
        adMarkers: List<LuxUiAdMarker>,
        scrub: LuxUiScrub?,
    ) : this(
        version,
        playhead,
        durationUs,
        durationKnown,
        live,
        atLiveEdge,
        window,
        buffered,
        adMarkers,
        scrub,
        chapters = emptyList(),
        ad = null,
    )

    public fun copy(
        version: Long = this.version,
        playhead: LuxUiPlayhead = this.playhead,
        durationUs: Long = this.durationUs,
        durationKnown: Boolean = this.durationKnown,
        live: Boolean = this.live,
        atLiveEdge: Boolean = this.atLiveEdge,
        window: LuxUiSpan = this.window,
        buffered: List<LuxUiSpan> = this.buffered,
        adMarkers: List<LuxUiAdMarker> = this.adMarkers,
        scrub: LuxUiScrub? = this.scrub,
    ): LuxUiSeekBar =
        LuxUiSeekBar(
            version,
            playhead,
            durationUs,
            durationKnown,
            live,
            atLiveEdge,
            window,
            buffered,
            adMarkers,
            scrub,
            chapters,
            ad,
        )

    public fun positionUsAt(nowUs: Long): Long {
        val elapsed = (nowUs - playhead.anchorUs) * playhead.rate
        val position = playhead.positionUs + elapsed.toLong()
        return if (window.endUs > window.startUs) position.coerceIn(window.startUs, window.endUs) else position
    }
}

public data class LuxUiFocusEdge(
    val id: String,
    val up: String?,
    val down: String?,
    val left: String?,
    val right: String?,
)

public data class LuxUiFocus(
    val version: Long,
    val target: String?,
    val restore: String,
    val edges: List<LuxUiFocusEdge>,
)

public data class LuxUiAnnouncement(
    val sequence: Long,
    val key: String,
    val args: Map<String, Any>,
    val politeness: LuxUiPoliteness,
)

public data class LuxUiAnnouncements(val version: Long, val queue: List<LuxUiAnnouncement>)

public data class LuxUiError(val code: Int, val retryable: Boolean)

public data class LuxUiWarning(
    val code: Int,
    val severity: LuxUiSeverity,
    val retryable: Boolean,
    val sequence: Long,
)

public data class LuxUiNotice(
    val code: Int,
    val sequence: Long,
)

public data class LuxUiAd(
    val active: Boolean,
    val owner: LuxUiAdOwner,
    val skip: LuxUiSkip,
    val phase: LuxUiAdState,
    val providerOwnsSkip: Boolean,
    val showCountdown: Boolean,
    val showPodPosition: Boolean,
    val countdownSeconds: Int,
    val podIndex: Int,
    val podSize: Int,
)

public data class LuxUiPictureInPicture(
    val suspended: Boolean,
    val held: Boolean,
    val restore: LuxUiPresentation,
    val captionsMirrored: Boolean,
)

public data class LuxUiAspectRatio(
    val width: Long,
    val height: Long,
)

public data class LuxUiModes(
    val version: Long,
    val phase: LuxUiPhase,
    val spinner: Boolean,
    val error: LuxUiError?,
    val chromeVisible: Boolean,
    val ad: LuxUiAd,
    val presentation: LuxUiPresentation,
    val pictureInPicture: LuxUiPictureInPicture,
    val layout: LuxUiLayout,
    val rightToLeft: Boolean,
    val controlBarRightToLeft: Boolean,
    val videoFit: LuxUiVideoFit,
    val videoFillMode: LuxUiVideoFillMode = LuxUiVideoFillMode.Solid,
    val videoFillColor: String = "",
    val warning: LuxUiWarning? = null,
    val pictureAspectRatio: LuxUiAspectRatio? = null,
    val notice: LuxUiNotice? = null,
)
