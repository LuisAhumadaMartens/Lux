package cat.lux.core

public data class LuxStitchedAdBreak(
    val id: String,
    val start: Double,
    val duration: Double,
    val skipControlOffset: Double? = null,
    val skipControlDuration: Double? = null,
    val restrictSkip: Boolean = false,
    val restrictJump: Boolean = false,
)

public data class LuxServerGuidedAdBreak(
    val id: String,
    val contentStart: Double,
    val duration: Double,
    val resumeOffset: Double? = null,
    val skipControlOffset: Double? = null,
    val skipControlDuration: Double? = null,
    val restrictSkip: Boolean = false,
    val restrictJump: Boolean = false,
)

public data class LuxClientSideAdBreak(val id: String, val contentStart: Double)

public data class LuxAdBreak(
    val id: String,
    val start: Double,
    val end: Double,
    val contentStart: Double,
    val contentResume: Double,
    val skipControlOffset: Double?,
    val skipControlDuration: Double?,
    val restrictSkip: Boolean,
    val restrictJump: Boolean,
)

public data class LuxLinearAd(
    val position: Double,
    val duration: Double?,
    val readyState: Int,
    val paused: Boolean,
    val complete: Boolean,
    val vastError: Int,
)

public interface LuxAdTimeMapping {
    public fun hasMapping(): Boolean

    public fun contentTimeForStreamTime(streamTime: Double): Double

    public fun streamTimeForContentTime(contentTime: Double): Double

    public fun previousBreakForStreamTime(streamTime: Double): LuxAdBreak?
}

internal class LuxAdTimeMappingAdapter(private val mapping: LuxAdTimeMapping) {
    fun hasMapping(): Boolean = mapping.hasMapping()

    fun contentTime(streamTime: Double): Double = mapping.contentTimeForStreamTime(streamTime)

    fun streamTime(contentTime: Double): Double = mapping.streamTimeForContentTime(contentTime)

    fun previousBreak(streamTime: Double, times: DoubleArray): ByteArray? {
        val found = mapping.previousBreakForStreamTime(streamTime) ?: return null
        times[0] = found.start
        times[1] = found.end
        times[2] = found.contentStart
        times[3] = found.contentResume
        return found.id.utf8()
    }
}

public enum class LuxAdRestrictionKind(public val value: Int) {
    Seek(0),
    PlaybackRate(1),
}

public data class LuxAdRestriction(val kind: LuxAdRestrictionKind, val breakId: String, val requested: Double)

public enum class LuxTimedMetadataKind(public val value: Int) {
    Emsg(0),
    Id3(1),
}

public class LuxTimedMetadata(
    public val kind: LuxTimedMetadataKind,
    public val scheme: String,
    public val value: String,
    public val id: Long,
    public val startTime: Double,
    public val duration: Double,
    public val payload: ByteArray,
)

public data class LuxCaptionFrame(val version: Long, val showing: Int, val cueCount: Int, val json: String)

internal const val AD_HAS_SKIP_CONTROL_OFFSET = 1
internal const val AD_HAS_SKIP_CONTROL_DURATION = 2
internal const val AD_RESTRICT_SKIP = 4
internal const val AD_RESTRICT_JUMP = 8
internal const val AD_HAS_RESUME_OFFSET = 16
internal const val AD_BREAK_DOUBLE_COUNT = 6
internal const val LINEAR_AD_DOUBLE_COUNT = 2
internal const val LINEAR_AD_INT_COUNT = 3
internal const val LINEAR_AD_PAUSED = 1
internal const val LINEAR_AD_COMPLETE = 2

internal class EncodedIds(val bytes: ByteArray, val sizes: IntArray) {
    companion object {
        fun of(ids: List<String>): EncodedIds {
            val encoded = ids.map { it.utf8() }
            val bytes = ByteArray(encoded.sumOf { it.size })
            var offset = 0
            encoded.forEach {
                it.copyInto(bytes, offset)
                offset += it.size
            }
            return EncodedIds(bytes, IntArray(encoded.size) { encoded[it].size })
        }
    }
}

internal fun adBreakFlags(
    skipControlOffset: Double?,
    skipControlDuration: Double?,
    restrictSkip: Boolean,
    restrictJump: Boolean,
): Int =
    (if (skipControlOffset != null) AD_HAS_SKIP_CONTROL_OFFSET else 0) or
        (if (skipControlDuration != null) AD_HAS_SKIP_CONTROL_DURATION else 0) or
        (if (restrictSkip) AD_RESTRICT_SKIP else 0) or
        (if (restrictJump) AD_RESTRICT_JUMP else 0)

internal fun adBreakFrom(id: String, values: DoubleArray, flags: Int): LuxAdBreak =
    LuxAdBreak(
        id = id,
        start = values[0],
        end = values[1],
        contentStart = values[2],
        contentResume = values[3],
        skipControlOffset = values[4].takeIf { flags and AD_HAS_SKIP_CONTROL_OFFSET != 0 },
        skipControlDuration = values[5].takeIf { flags and AD_HAS_SKIP_CONTROL_DURATION != 0 },
        restrictSkip = flags and AD_RESTRICT_SKIP != 0,
        restrictJump = flags and AD_RESTRICT_JUMP != 0,
    )

internal fun linearAdFrom(doubles: DoubleArray, ints: IntArray): LuxLinearAd =
    LuxLinearAd(
        position = doubles[0],
        duration = doubles[1].takeUnless { it.isNaN() },
        readyState = ints[0],
        paused = ints[2] and LINEAR_AD_PAUSED != 0,
        complete = ints[2] and LINEAR_AD_COMPLETE != 0,
        vastError = ints[1],
    )
