package cat.lux.ima

import cat.lux.LuxUiAdEvent
import cat.lux.LuxUiAdFlag
import cat.lux.core.LuxClientSideAdBreak
import cat.lux.core.LuxUiProviderAdEvent
import kotlin.math.abs
import kotlin.math.max

internal data class ImaAdFacts(
    val adPosition: Int = 1,
    val totalAds: Int = 1,
    val skippable: Boolean = false,
    val skipOffsetSeconds: Double = Double.NaN,
    val positionSeconds: Double = Double.NaN,
)

internal fun imaBreaks(cuePoints: List<Float>): List<LuxClientSideAdBreak> =
    cuePoints
        .filterNot { it.isNaN() }
        .map { if (it < 0f) Double.POSITIVE_INFINITY else it.toDouble() }
        .distinct()
        .sorted()
        .mapIndexed { index, start -> LuxClientSideAdBreak("ima-cue-$index", start) }

internal fun imaBreakId(breaks: List<LuxClientSideAdBreak>, timeOffset: Double, podIndex: Int): String {
    val start = if (timeOffset < 0.0) Double.POSITIVE_INFINITY else timeOffset
    val match =
        breaks.firstOrNull { it.contentStart == start }
            ?: breaks.firstOrNull { it.contentStart.isFinite() && abs(it.contentStart - start) <= CUE_TOLERANCE }
    return match?.id ?: "ima-pod-$podIndex"
}

internal fun imaUiEvent(type: LuxUiAdEvent, facts: ImaAdFacts = ImaAdFacts()): LuxUiProviderAdEvent {
    val flags = mutableSetOf(LuxUiAdFlag.ProviderRendersUi, LuxUiAdFlag.ProviderOwnsSkip)
    if (facts.skippable) flags.add(LuxUiAdFlag.Skippable)
    return LuxUiProviderAdEvent(
        type = type,
        flags = flags,
        podPosition = max(facts.adPosition - 1, 0),
        podSize = max(facts.totalAds, 0),
        positionSeconds = facts.positionSeconds,
        skipOffsetSeconds =
            if (facts.skippable && facts.skipOffsetSeconds >= 0.0) facts.skipOffsetSeconds else Double.NaN,
    )
}

private const val CUE_TOLERANCE = 1.0
