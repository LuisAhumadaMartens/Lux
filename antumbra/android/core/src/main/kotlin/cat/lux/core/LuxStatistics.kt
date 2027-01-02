package cat.lux.core

import cat.lux.LuxStatistic

public class LuxStatistics internal constructor(
    private val longs: LongArray,
    private val doubles: DoubleArray,
) {
    public val averageInitialStartupTimeSeconds: Double?
        get() = double(LuxStatistic.AverageInitialStartupTime, 0)

    public val startupFailures: Long?
        get() = long(LuxStatistic.StartupFailures, 1)

    public val playbackFailurePercentage: Double?
        get() = double(LuxStatistic.PlaybackFailurePercentage, 1)

    public val averagePlaybackStalledCount: Double?
        get() = double(LuxStatistic.AveragePlaybackStalledCount, 2)

    public val averageStalledTimePercentage: Double?
        get() = double(LuxStatistic.AverageStalledTimePercentage, 3)

    public val averagePlaybackBitrateKbps: Double?
        get() = double(LuxStatistic.AveragePlaybackBitrate, 4)

    public val averageSegmentBitrateBps: Double?
        get() = double(LuxStatistic.AverageSegmentBitrate, 5)

    public val renditionSwitchCount: Long?
        get() = long(LuxStatistic.RenditionSwitchCount, 2)

    public val droppedFrames: Long?
        get() = long(LuxStatistic.DroppedFrames, 3)

    public val liveLatencyMillis: Double?
        get() = double(LuxStatistic.LiveLatency, 6)

    public val displayWidth: Long?
        get() = long(LuxStatistic.DisplayWidth, 4)

    public val displayHeight: Long?
        get() = long(LuxStatistic.DisplayHeight, 5)

    public val overloadHeight: Long?
        get() = long(LuxStatistic.OverloadHeight, 6)

    public val renditionCapHeight: Long?
        get() = long(LuxStatistic.RenditionCapHeight, 7)

    public val renditionCapReason: Long?
        get() = long(LuxStatistic.RenditionCapReason, 8)

    public val playbackPath: Long?
        get() = long(LuxStatistic.PlaybackPath, 9)

    public val playbackPathReason: Long?
        get() = long(LuxStatistic.PlaybackPathReason, 10)

    public val audioUnderruns: Long?
        get() = long(LuxStatistic.AudioUnderruns, 11)

    public fun isPresent(statistic: LuxStatistic): Boolean =
        (longs[0] ushr statistic.value.toInt()) and 1L != 0L

    private fun double(statistic: LuxStatistic, index: Int): Double? =
        if (isPresent(statistic)) doubles[index] else null

    private fun long(statistic: LuxStatistic, index: Int): Long? =
        if (isPresent(statistic)) longs[index] else null
}
