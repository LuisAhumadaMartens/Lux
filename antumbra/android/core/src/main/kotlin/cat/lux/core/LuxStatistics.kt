package cat.lux.core

import cat.lux.LuxStatistic

class LuxStatistics internal constructor(
    private val longs: LongArray,
    private val doubles: DoubleArray,
) {
    val averageInitialStartupTimeSeconds: Double?
        get() = double(LuxStatistic.AverageInitialStartupTime, 0)

    val startupFailures: Long?
        get() = long(LuxStatistic.StartupFailures, 1)

    val playbackFailurePercentage: Double?
        get() = double(LuxStatistic.PlaybackFailurePercentage, 1)

    val averagePlaybackStalledCount: Double?
        get() = double(LuxStatistic.AveragePlaybackStalledCount, 2)

    val averageStalledTimePercentage: Double?
        get() = double(LuxStatistic.AverageStalledTimePercentage, 3)

    val averagePlaybackBitrateKbps: Double?
        get() = double(LuxStatistic.AveragePlaybackBitrate, 4)

    val averageSegmentBitrateBps: Double?
        get() = double(LuxStatistic.AverageSegmentBitrate, 5)

    val renditionSwitchCount: Long?
        get() = long(LuxStatistic.RenditionSwitchCount, 2)

    val droppedFrames: Long?
        get() = long(LuxStatistic.DroppedFrames, 3)

    val liveLatencyMillis: Double?
        get() = double(LuxStatistic.LiveLatency, 6)

    val displayWidth: Long?
        get() = long(LuxStatistic.DisplayWidth, 4)

    val displayHeight: Long?
        get() = long(LuxStatistic.DisplayHeight, 5)

    val overloadHeight: Long?
        get() = long(LuxStatistic.OverloadHeight, 6)

    val renditionCapHeight: Long?
        get() = long(LuxStatistic.RenditionCapHeight, 7)

    val renditionCapReason: Long?
        get() = long(LuxStatistic.RenditionCapReason, 8)

    val playbackPath: Long?
        get() = long(LuxStatistic.PlaybackPath, 9)

    val playbackPathReason: Long?
        get() = long(LuxStatistic.PlaybackPathReason, 10)

    fun isPresent(statistic: LuxStatistic): Boolean =
        (longs[0] ushr statistic.value.toInt()) and 1L != 0L

    private fun double(statistic: LuxStatistic, index: Int): Double? =
        if (isPresent(statistic)) doubles[index] else null

    private fun long(statistic: LuxStatistic, index: Int): Long? =
        if (isPresent(statistic)) longs[index] else null
}
