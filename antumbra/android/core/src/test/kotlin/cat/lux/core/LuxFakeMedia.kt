package cat.lux.core

internal class FakeAudioTrack(val ints: IntArray, val strings: String)

internal class FakeTextTrack(val kind: Int, val label: String, val language: String, var mode: Int = 0)

internal class FakeMediaBindings : LuxMediaBindings {
    val calls = mutableListOf<String>()
    var audio = listOf<FakeAudioTrack>()
    val textItems = mutableListOf<FakeTextTrack>()
    val restrictions = ArrayDeque<Pair<String, Double>>()
    val metadata = ArrayDeque<Pair<LongArray, ByteArray>>()
    var adIds = ""
    var adIdSizes = IntArray(0)
    var adValues = DoubleArray(0)
    var adFlags = IntArray(0)
    var currentBreak: String? = null
    var preparedAd: String? = null
    var playingAd: String? = null
    var linearBreak: String? = null
    var linearAdPaused = false
    var linearBreakTime = 0.0
    var mapping: LuxAdTimeMappingAdapter? = null

    var refuseMapping = false

    override fun setAdTimeMapping(handle: Long, adapter: LuxAdTimeMappingAdapter?): Boolean {
        if (adapter != null && refuseMapping) return false
        calls.add(if (adapter == null) "mapping cleared" else "mapping set")
        mapping = adapter
        return true
    }

    override fun audioTrackCount(handle: Long): Int = audio.size

    override fun audioTrack(handle: Long, index: Int, ints: IntArray): ByteArray {
        audio[index].ints.copyInto(ints)
        return audio[index].strings.utf8()
    }

    override fun selectAudioTrack(handle: Long, id: ByteArray): Boolean = false

    override fun videoTrackCount(handle: Long): Int = 0

    override fun videoTrack(handle: Long, index: Int, longs: LongArray): ByteArray = ByteArray(0)

    override fun selectVideoTrack(handle: Long, id: ByteArray): Boolean = false

    override fun clearVideoTrackSelection(handle: Long): Boolean = false

    override fun textTrackCount(handle: Long): Int = textItems.size

    override fun textTrackInfo(handle: Long, index: Int, ints: IntArray) {
        intArrayOf(textItems[index].kind, textItems[index].mode).copyInto(ints)
    }

    override fun textTrackString(handle: Long, index: Int, field: Int): ByteArray =
        listOf("", textItems[index].label, textItems[index].language)[field].utf8()

    override fun setTextTrackMode(handle: Long, index: Int, mode: Int) {
        textItems[index].mode = mode
    }

    override fun addTextTrack(handle: Long, kind: Int, label: ByteArray, language: ByteArray): Int {
        textItems.add(FakeTextTrack(kind, label.text(), language.text()))
        return textItems.lastIndex
    }

    override fun addTextTrackFromUrl(
        handle: Long,
        kind: Int,
        url: ByteArray,
        label: ByteArray,
        language: ByteArray,
    ): Int = 0

    override fun removeTextTrack(handle: Long, index: Int) {
        textItems.removeAt(index)
    }

    override fun activeCueCount(handle: Long, index: Int): Int = 0

    override fun activeCue(handle: Long, index: Int, cue: Int, longs: LongArray, doubles: DoubleArray): ByteArray =
        ByteArray(0)

    override fun cueCount(handle: Long, index: Int): Int = 0

    override fun cueSizes(handle: Long, index: Int, cue: Int, sizes: IntArray) = Unit

    override fun readCue(
        handle: Long,
        index: Int,
        cue: Int,
        longs: LongArray,
        doubles: DoubleArray,
        runLongs: LongArray,
        runDoubles: DoubleArray,
        dataCapacity: Int,
    ): ByteArray = ByteArray(0)

    override fun addCue(
        handle: Long,
        index: Int,
        longs: LongArray,
        doubles: DoubleArray,
        runLongs: LongArray,
        runDoubles: DoubleArray,
        data: ByteArray,
    ): LongArray = longArrayOf(0, 0)

    override fun addBitmapCue(
        handle: Long,
        index: Int,
        longs: LongArray,
        doubles: DoubleArray,
        rgba: ByteArray,
    ): LongArray = longArrayOf(0, 0)

    override fun removeCue(handle: Long, index: Int, id: Long) = Unit

    override fun setStitchedAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
        flags: IntArray,
    ): Boolean = recordBreaks(ids, idSizes, values, flags)

    override fun setServerGuidedAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
        flags: IntArray,
    ): Boolean = recordBreaks(ids, idSizes, values, flags)

    override fun setClientSideAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
    ): Boolean = recordBreaks(ids, idSizes, values, IntArray(0))

    override fun reportClientSideAdBreak(handle: Long, id: ByteArray, time: Double): Boolean = false

    override fun endClientSideAdBreak(handle: Long) = Unit

    override fun adBreakCount(handle: Long): Int = 0

    override fun adBreak(handle: Long, index: Int, doubles: DoubleArray, flags: IntArray): ByteArray = ByteArray(0)

    override fun currentAdBreak(handle: Long, doubles: DoubleArray, flags: IntArray): ByteArray? {
        val id = currentBreak ?: return null
        doubleArrayOf(1.0, 3.0, 1.0, 1.0, 0.5, 0.0).copyInto(doubles)
        flags[0] = AD_HAS_SKIP_CONTROL_OFFSET or AD_RESTRICT_JUMP
        return id.utf8()
    }

    override fun getCurrentAdBreakTime(handle: Long): Double = 0.0

    override fun prepareLinearAd(handle: Long, url: ByteArray): Boolean {
        preparedAd = url.text().takeIf { it.isNotEmpty() }
        return preparedAd != null
    }

    override fun startLinearAd(handle: Long, url: ByteArray, breakId: ByteArray): Boolean {
        if (url.isEmpty()) {
            return false
        }
        playingAd = url.text()
        linearBreak = breakId.text()
        linearAdPaused = false
        if (preparedAd == playingAd) {
            preparedAd = null
        }
        return true
    }

    override fun linearAd(handle: Long, prepared: Boolean, doubles: DoubleArray, ints: IntArray): Boolean {
        if ((if (prepared) preparedAd else playingAd) == null) {
            return false
        }
        doubles[0] = if (prepared) 0.0 else 2.5
        doubles[1] = if (prepared) Double.NaN else 10.0
        ints[0] = if (prepared) 0 else 4
        ints[1] = if (prepared) 401 else 0
        ints[2] = if (prepared || linearAdPaused) LINEAR_AD_PAUSED else LINEAR_AD_COMPLETE
        return true
    }

    override fun setLinearAdPaused(handle: Long, paused: Boolean) {
        linearAdPaused = paused
    }

    override fun setLinearAdBreakTime(handle: Long, seconds: Double) {
        linearBreakTime = seconds
    }

    override fun endLinearAd(handle: Long) {
        playingAd = null
    }

    override fun canSkipAdBreak(handle: Long): Boolean = false

    override fun skipAdBreak(handle: Long): Boolean = false

    override fun setAdRestrictionsEnabled(handle: Long, enabled: Boolean) {
        calls.add("restrictions $enabled")
    }

    override fun pollAdRestriction(handle: Long, ints: IntArray, doubles: DoubleArray): ByteArray? {
        val next = restrictions.removeFirstOrNull() ?: return null
        ints[0] = LuxAdRestrictionKind.PlaybackRate.value
        doubles[0] = next.second
        return next.first.utf8()
    }

    override fun setTimedMetadataEnabled(handle: Long, enabled: Boolean) {
        calls.add("metadata $enabled")
    }

    override fun pollTimedMetadata(handle: Long, longs: LongArray, doubles: DoubleArray): ByteArray? {
        val next = metadata.removeFirstOrNull() ?: return null
        next.first.copyInto(longs)
        doubles[0] = 2.0
        doubles[1] = 0.5
        return next.second
    }

    override fun takeCaptionFrame(handle: Long, longs: LongArray): ByteArray? = null

    private fun recordBreaks(ids: ByteArray, idSizes: IntArray, values: DoubleArray, flags: IntArray): Boolean {
        adIds = ids.text()
        adIdSizes = idSizes
        adValues = values
        adFlags = flags
        return true
    }
}
