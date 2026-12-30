package cat.lux.ima

public enum class LuxImaAdEventType {
    Loaded,
    BreakStarted,
    Started,
    FirstQuartile,
    Midpoint,
    ThirdQuartile,
    Paused,
    Resumed,
    SkippableStateChanged,
    Clicked,
    Skipped,
    Completed,
    BreakEnded,
    AllAdsCompleted,
}

public data class LuxImaAdEvent(
    val type: LuxImaAdEventType,
    val adPosition: Int,
    val totalAds: Int,
)

public interface LuxImaAdsListener {
    public fun onAdEvent(event: LuxImaAdEvent) {}

    public fun onAdError(code: Int, message: String) {}

    public fun onObstructionsRegistered(count: Int) {}

    public fun onObstructionsUnregistered() {}
}

public enum class LuxImaObstructionPurpose {
    VideoControls,
    CloseAd,
    NotVisible,
    Other,
}
