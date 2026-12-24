package cat.lux.core

public data class LuxPlaybackState(
    val source: String,
    val paused: Boolean,
    val ended: Boolean,
    val seeking: Boolean,
    val readyState: Int,
    val networkState: Int,
    val autoplay: Boolean,
    val loop: Boolean,
    val muted: Boolean,
    val volume: Double,
    val playbackRate: Double,
    val error: LuxPlayerError?,
)

public data class LuxTimeline(
    val currentTime: Double,
    val duration: Double,
    val buffered: List<LuxTimeRange>,
    val seekable: List<LuxTimeRange>,
)
