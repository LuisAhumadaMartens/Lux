package cat.lux.core

import cat.lux.LuxAssCuePlacement
import cat.lux.LuxAudioTrackKind
import cat.lux.LuxStyledCueFlag
import cat.lux.LuxStyledRunFlag
import cat.lux.LuxTextEmphasisPosition
import cat.lux.LuxTextEmphasisStyle
import cat.lux.LuxTextEmphasisSymbol
import cat.lux.LuxTextTrackKind
import cat.lux.LuxTextTrackMode
import cat.lux.LuxVideoCodecFamily
import cat.lux.LuxVideoDynamicRange
import cat.lux.LuxVideoTrackKind

public data class LuxAudioTrack(
    val id: String,
    val kind: LuxAudioTrackKind,
    val label: String,
    val language: String,
    val enabled: Boolean,
)

public data class LuxVideoTrack(
    val id: String,
    val kind: LuxVideoTrackKind,
    val label: String,
    val language: String,
    val selected: Boolean,
    val height: Int,
    val bitrateBitsPerSecond: Long,
    val codec: String,
    val width: Int = 0,
    val codecFamily: LuxVideoCodecFamily = LuxVideoCodecFamily.Unknown,
    val frameRate: Double = 0.0,
    val dynamicRange: LuxVideoDynamicRange = LuxVideoDynamicRange.Sdr,
    val playable: Boolean = true,
)

public data class LuxTextTrack(
    val index: Int,
    val id: String,
    val kind: LuxTextTrackKind,
    val label: String,
    val language: String,
    val mode: LuxTextTrackMode,
)

public data class LuxTrackList(
    val audio: List<LuxAudioTrack>,
    val video: List<LuxVideoTrack>,
    val text: List<LuxTextTrack>,
)

public data class LuxActiveCue(val id: Long, val startTime: Double, val endTime: Double, val text: String)

public data class LuxTextRun(
    val text: String,
    val voice: String = "",
    val language: String = "",
    val classes: List<String> = emptyList(),
    val flags: Set<LuxStyledRunFlag> = emptySet(),
    val timestamp: Double = 0.0,
    val fontFamily: String = "",
    val fontSize: Double = 0.0,
    val foregroundArgb: Int = -1,
    val backgroundArgb: Int = 0,
    val color: String = "",
    val emphasisStyle: LuxTextEmphasisStyle = LuxTextEmphasisStyle.None,
    val emphasisSymbol: LuxTextEmphasisSymbol = LuxTextEmphasisSymbol.Circle,
    val emphasisPosition: LuxTextEmphasisPosition = LuxTextEmphasisPosition.Outside,
    val emphasisArgb: Int = 0,
)

public data class LuxTextCue(
    val startTime: Double,
    val endTime: Double,
    val runs: List<LuxTextRun>,
    val id: Long? = null,
    val flags: Set<LuxStyledCueFlag> = setOf(LuxStyledCueFlag.SnapToLines, LuxStyledCueFlag.LineAuto),
    val line: Double = 0.0,
    val position: Double = 50.0,
    val size: Double = 100.0,
    val region: String = "",
    val alignment: String = "center",
    val positionAlignment: String = "auto",
    val lineAlignment: String = "start",
    val rubyAnnotation: String = "",
    val fadeInSeconds: Double = 0.0,
    val fadeOutSeconds: Double = 0.0,
    val assPlacement: LuxAssCuePlacement = LuxAssCuePlacement.NotAss,
    val assScriptHeight: Double = 0.0,
    val shearPercent: Double = 0.0,
)

public data class LuxCueRegion(
    val xPercent: Double,
    val yPercent: Double,
    val widthPercent: Double,
    val heightPercent: Double,
)

public class LuxBitmapCue(
    public val startTime: Double,
    public val endTime: Double,
    public val width: Int,
    public val height: Int,
    public val rgba: ByteArray,
    public val region: LuxCueRegion? = null,
    public val id: Long? = null,
)
