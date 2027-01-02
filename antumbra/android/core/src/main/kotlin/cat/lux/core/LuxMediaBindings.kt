package cat.lux.core

internal interface LuxMediaBindings {
    fun audioTrackCount(handle: Long): Int
    fun audioTrack(handle: Long, index: Int, ints: IntArray): ByteArray
    fun selectAudioTrack(handle: Long, id: ByteArray): Boolean
    fun videoTrackCount(handle: Long): Int
    fun videoTrack(handle: Long, index: Int, longs: LongArray): ByteArray
    fun selectVideoTrack(handle: Long, id: ByteArray): Boolean
    fun clearVideoTrackSelection(handle: Long): Boolean
    fun textTrackCount(handle: Long): Int
    fun textTrackInfo(handle: Long, index: Int, ints: IntArray)
    fun textTrackString(handle: Long, index: Int, field: Int): ByteArray
    fun setTextTrackMode(handle: Long, index: Int, mode: Int)
    fun addTextTrack(handle: Long, kind: Int, label: ByteArray, language: ByteArray): Int
    fun addTextTrackFromUrl(handle: Long, kind: Int, url: ByteArray, label: ByteArray, language: ByteArray): Int
    fun removeTextTrack(handle: Long, index: Int)
    fun activeCueCount(handle: Long, index: Int): Int
    fun activeCue(handle: Long, index: Int, cue: Int, longs: LongArray, doubles: DoubleArray): ByteArray
    fun cueCount(handle: Long, index: Int): Int
    fun cueSizes(handle: Long, index: Int, cue: Int, sizes: IntArray)
    fun readCue(
        handle: Long,
        index: Int,
        cue: Int,
        longs: LongArray,
        doubles: DoubleArray,
        runLongs: LongArray,
        runDoubles: DoubleArray,
        dataCapacity: Int,
    ): ByteArray

    fun addCue(
        handle: Long,
        index: Int,
        longs: LongArray,
        doubles: DoubleArray,
        runLongs: LongArray,
        runDoubles: DoubleArray,
        data: ByteArray,
    ): LongArray

    fun addBitmapCue(handle: Long, index: Int, longs: LongArray, doubles: DoubleArray, rgba: ByteArray): LongArray
    fun removeCue(handle: Long, index: Int, id: Long)
    fun setStitchedAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
        flags: IntArray,
    ): Boolean

    fun setServerGuidedAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
        flags: IntArray,
    ): Boolean

    fun setClientSideAdBreaks(handle: Long, ids: ByteArray, idSizes: IntArray, values: DoubleArray): Boolean
    fun setAdTimeMapping(handle: Long, adapter: LuxAdTimeMappingAdapter?): Boolean
    fun reportClientSideAdBreak(handle: Long, id: ByteArray, time: Double): Boolean
    fun endClientSideAdBreak(handle: Long)
    fun adBreakCount(handle: Long): Int
    fun adBreak(handle: Long, index: Int, doubles: DoubleArray, flags: IntArray): ByteArray
    fun currentAdBreak(handle: Long, doubles: DoubleArray, flags: IntArray): ByteArray?
    fun getCurrentAdBreakTime(handle: Long): Double
    fun prepareLinearAd(handle: Long, url: ByteArray): Boolean
    fun startLinearAd(handle: Long, url: ByteArray, breakId: ByteArray): Boolean
    fun linearAd(handle: Long, prepared: Boolean, doubles: DoubleArray, ints: IntArray): Boolean
    fun setLinearAdPaused(handle: Long, paused: Boolean)
    fun setLinearAdBreakTime(handle: Long, seconds: Double)
    fun endLinearAd(handle: Long)
    fun canSkipAdBreak(handle: Long): Boolean
    fun skipAdBreak(handle: Long): Boolean
    fun setAdRestrictionsEnabled(handle: Long, enabled: Boolean)
    fun pollAdRestriction(handle: Long, ints: IntArray, doubles: DoubleArray): ByteArray?
    fun setTimedMetadataEnabled(handle: Long, enabled: Boolean)
    fun pollTimedMetadata(handle: Long, longs: LongArray, doubles: DoubleArray): ByteArray?
    fun takeCaptionFrame(handle: Long, longs: LongArray): ByteArray?
}

internal object NativeMediaBindings : LuxMediaBindings {
    override fun audioTrackCount(handle: Long): Int = LuxNative.audioTrackCount(handle)

    override fun audioTrack(handle: Long, index: Int, ints: IntArray): ByteArray =
        LuxNative.audioTrack(handle, index, ints)

    override fun selectAudioTrack(handle: Long, id: ByteArray): Boolean = LuxNative.selectAudioTrack(handle, id)

    override fun videoTrackCount(handle: Long): Int = LuxNative.videoTrackCount(handle)

    override fun videoTrack(handle: Long, index: Int, longs: LongArray): ByteArray =
        LuxNative.videoTrack(handle, index, longs)

    override fun selectVideoTrack(handle: Long, id: ByteArray): Boolean = LuxNative.selectVideoTrack(handle, id)

    override fun clearVideoTrackSelection(handle: Long): Boolean = LuxNative.clearVideoTrackSelection(handle)

    override fun textTrackCount(handle: Long): Int = LuxNative.textTrackCount(handle)

    override fun textTrackInfo(handle: Long, index: Int, ints: IntArray) =
        LuxNative.textTrackInfo(handle, index, ints)

    override fun textTrackString(handle: Long, index: Int, field: Int): ByteArray =
        LuxNative.textTrackString(handle, index, field)

    override fun setTextTrackMode(handle: Long, index: Int, mode: Int) =
        LuxNative.setTextTrackMode(handle, index, mode)

    override fun addTextTrack(handle: Long, kind: Int, label: ByteArray, language: ByteArray): Int =
        LuxNative.addTextTrack(handle, kind, label, language)

    override fun addTextTrackFromUrl(
        handle: Long,
        kind: Int,
        url: ByteArray,
        label: ByteArray,
        language: ByteArray,
    ): Int = LuxNative.addTextTrackFromUrl(handle, kind, url, label, language)

    override fun removeTextTrack(handle: Long, index: Int) = LuxNative.removeTextTrack(handle, index)

    override fun activeCueCount(handle: Long, index: Int): Int = LuxNative.activeCueCount(handle, index)

    override fun activeCue(handle: Long, index: Int, cue: Int, longs: LongArray, doubles: DoubleArray): ByteArray =
        LuxNative.activeCue(handle, index, cue, longs, doubles)

    override fun cueCount(handle: Long, index: Int): Int = LuxNative.cueCount(handle, index)

    override fun cueSizes(handle: Long, index: Int, cue: Int, sizes: IntArray) =
        LuxNative.cueSizes(handle, index, cue, sizes)

    override fun readCue(
        handle: Long,
        index: Int,
        cue: Int,
        longs: LongArray,
        doubles: DoubleArray,
        runLongs: LongArray,
        runDoubles: DoubleArray,
        dataCapacity: Int,
    ): ByteArray = LuxNative.readCue(handle, index, cue, longs, doubles, runLongs, runDoubles, dataCapacity)

    override fun addCue(
        handle: Long,
        index: Int,
        longs: LongArray,
        doubles: DoubleArray,
        runLongs: LongArray,
        runDoubles: DoubleArray,
        data: ByteArray,
    ): LongArray = LuxNative.addCue(handle, index, longs, doubles, runLongs, runDoubles, data)

    override fun addBitmapCue(
        handle: Long,
        index: Int,
        longs: LongArray,
        doubles: DoubleArray,
        rgba: ByteArray,
    ): LongArray = LuxNative.addBitmapCue(handle, index, longs, doubles, rgba)

    override fun removeCue(handle: Long, index: Int, id: Long) = LuxNative.removeCue(handle, index, id)

    override fun setStitchedAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
        flags: IntArray,
    ): Boolean = LuxNative.setStitchedAdBreaks(handle, ids, idSizes, values, flags)

    override fun setServerGuidedAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
        flags: IntArray,
    ): Boolean = LuxNative.setServerGuidedAdBreaks(handle, ids, idSizes, values, flags)

    override fun setClientSideAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
    ): Boolean = LuxNative.setClientSideAdBreaks(handle, ids, idSizes, values)

    override fun reportClientSideAdBreak(handle: Long, id: ByteArray, time: Double): Boolean =
        LuxNative.reportClientSideAdBreak(handle, id, time)

    override fun endClientSideAdBreak(handle: Long) = LuxNative.endClientSideAdBreak(handle)

    override fun setAdTimeMapping(handle: Long, adapter: LuxAdTimeMappingAdapter?) =
        LuxNative.setAdTimeMapping(handle, adapter)

    override fun adBreakCount(handle: Long): Int = LuxNative.adBreakCount(handle)

    override fun adBreak(handle: Long, index: Int, doubles: DoubleArray, flags: IntArray): ByteArray =
        LuxNative.adBreak(handle, index, doubles, flags)

    override fun currentAdBreak(handle: Long, doubles: DoubleArray, flags: IntArray): ByteArray? =
        LuxNative.currentAdBreak(handle, doubles, flags)

    override fun getCurrentAdBreakTime(handle: Long): Double = LuxNative.getCurrentAdBreakTime(handle)

    override fun prepareLinearAd(handle: Long, url: ByteArray): Boolean = LuxNative.prepareLinearAd(handle, url)

    override fun startLinearAd(handle: Long, url: ByteArray, breakId: ByteArray): Boolean =
        LuxNative.startLinearAd(handle, url, breakId)

    override fun linearAd(handle: Long, prepared: Boolean, doubles: DoubleArray, ints: IntArray): Boolean =
        LuxNative.linearAd(handle, prepared, doubles, ints)

    override fun setLinearAdPaused(handle: Long, paused: Boolean) = LuxNative.setLinearAdPaused(handle, paused)

    override fun setLinearAdBreakTime(handle: Long, seconds: Double) =
        LuxNative.setLinearAdBreakTime(handle, seconds)

    override fun endLinearAd(handle: Long) = LuxNative.endLinearAd(handle)

    override fun canSkipAdBreak(handle: Long): Boolean = LuxNative.canSkipAdBreak(handle)

    override fun skipAdBreak(handle: Long): Boolean = LuxNative.skipAdBreak(handle)

    override fun setAdRestrictionsEnabled(handle: Long, enabled: Boolean) =
        LuxNative.setAdRestrictionsEnabled(handle, enabled)

    override fun pollAdRestriction(handle: Long, ints: IntArray, doubles: DoubleArray): ByteArray? =
        LuxNative.pollAdRestriction(handle, ints, doubles)

    override fun setTimedMetadataEnabled(handle: Long, enabled: Boolean) =
        LuxNative.setTimedMetadataEnabled(handle, enabled)

    override fun pollTimedMetadata(handle: Long, longs: LongArray, doubles: DoubleArray): ByteArray? =
        LuxNative.pollTimedMetadata(handle, longs, doubles)

    override fun takeCaptionFrame(handle: Long, longs: LongArray): ByteArray? =
        LuxNative.takeCaptionFrame(handle, longs)
}
