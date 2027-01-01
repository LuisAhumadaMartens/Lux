package cat.lux.core

import android.view.Surface

internal object LuxNative {
    init {
        System.loadLibrary("lux")
    }

    @JvmStatic external fun apiVersion(): Int
    @JvmStatic external fun negotiateVersion(requested: Int): Int
    @JvmStatic external fun diagnostics(): LongArray
    @JvmStatic external fun statusCodes(): IntArray
    @JvmStatic external fun errorCodes(): IntArray

    @JvmStatic external fun create(
        listener: Runnable,
        headless: Boolean,
        transport: LuxHttpTransportAdapter?,
        diagnostics: LuxDiagnosticsAdapter?,
    ): Long

    @JvmStatic external fun httpRespond(
        request: Long,
        status: Int,
        protocol: Int,
        buffered: Boolean,
        finalUrl: ByteArray,
        headers: Array<ByteArray>,
    ): Int

    @JvmStatic external fun httpReceive(request: Long, data: ByteArray, offset: Int, length: Int): Int

    @JvmStatic external fun httpFinish(request: Long): Int

    @JvmStatic external fun httpFail(request: Long, failure: Int): Int
    @JvmStatic external fun destroy(handle: Long)
    @JvmStatic external fun setVideoSurface(handle: Long, surface: Surface?)

    @JvmStatic external fun getSource(handle: Long): ByteArray
    @JvmStatic external fun setSource(handle: Long, source: ByteArray)
    @JvmStatic external fun load(handle: Long)
    @JvmStatic external fun play(handle: Long)
    @JvmStatic external fun playWithId(handle: Long, requestId: Long)
    @JvmStatic external fun pause(handle: Long)
    @JvmStatic external fun fastSeek(handle: Long, seconds: Double)
    @JvmStatic external fun canPlayType(handle: Long, type: ByteArray): Int

    @JvmStatic external fun getPaused(handle: Long): Boolean
    @JvmStatic external fun getEnded(handle: Long): Boolean
    @JvmStatic external fun getSeeking(handle: Long): Boolean
    @JvmStatic external fun getAutoplay(handle: Long): Boolean
    @JvmStatic external fun setAutoplay(handle: Long, value: Boolean)
    @JvmStatic external fun getLoop(handle: Long): Boolean
    @JvmStatic external fun setLoop(handle: Long, value: Boolean)
    @JvmStatic external fun getMuted(handle: Long): Boolean
    @JvmStatic external fun setMuted(handle: Long, value: Boolean)
    @JvmStatic external fun getPreservesPitch(handle: Long): Boolean
    @JvmStatic external fun setPreservesPitch(handle: Long, value: Boolean)

    @JvmStatic external fun getDuration(handle: Long): Double
    @JvmStatic external fun getCurrentTime(handle: Long): Double
    @JvmStatic external fun setCurrentTime(handle: Long, seconds: Double)
    @JvmStatic external fun getVolume(handle: Long): Double
    @JvmStatic external fun setVolume(handle: Long, volume: Double)
    @JvmStatic external fun getPlaybackRate(handle: Long): Double
    @JvmStatic external fun setPlaybackRate(handle: Long, rate: Double)
    @JvmStatic external fun getDefaultPlaybackRate(handle: Long): Double
    @JvmStatic external fun setDefaultPlaybackRate(handle: Long, rate: Double)
    @JvmStatic external fun getContentTime(handle: Long): Double

    @JvmStatic external fun getPreload(handle: Long): Int
    @JvmStatic external fun setPreload(handle: Long, preload: Int)
    @JvmStatic external fun getReadyState(handle: Long): Int
    @JvmStatic external fun getNetworkState(handle: Long): Int

    @JvmStatic external fun timeRangeCount(handle: Long, kind: Int): Int
    @JvmStatic external fun timeRange(handle: Long, kind: Int, index: Int): DoubleArray

    @JvmStatic external fun getStartDate(handle: Long): LongArray
    @JvmStatic external fun dateAt(handle: Long, seconds: Double): LongArray
    @JvmStatic external fun seekToLive(handle: Long): Boolean
    @JvmStatic external fun isAtLiveEdge(handle: Long): Boolean
    @JvmStatic external fun getLiveLatency(handle: Long): Double
    @JvmStatic external fun getTargetLatency(handle: Long): Double
    @JvmStatic external fun seekToContentTime(handle: Long, seconds: Double): Boolean

    @JvmStatic external fun getStatistics(handle: Long, longs: LongArray, doubles: DoubleArray)
    @JvmStatic external fun getError(handle: Long, code: IntArray): ByteArray
    @JvmStatic external fun pollEntry(handle: Long, longs: LongArray, doubles: DoubleArray): ByteArray?

    @JvmStatic external fun settingsGet(handle: Long, key: ByteArray): ByteArray
    @JvmStatic external fun settingsSet(handle: Long, key: ByteArray, value: ByteArray)
    @JvmStatic external fun settingsSetApp(handle: Long, key: ByteArray, value: ByteArray)
    @JvmStatic external fun settingsResetUser(handle: Long, key: ByteArray)

    @JvmStatic external fun audioTrackCount(handle: Long): Int
    @JvmStatic external fun audioTrack(handle: Long, index: Int, ints: IntArray): ByteArray
    @JvmStatic external fun selectAudioTrack(handle: Long, id: ByteArray): Boolean
    @JvmStatic external fun videoTrackCount(handle: Long): Int
    @JvmStatic external fun videoTrack(handle: Long, index: Int, longs: LongArray): ByteArray
    @JvmStatic external fun selectVideoTrack(handle: Long, id: ByteArray): Boolean
    @JvmStatic external fun clearVideoTrackSelection(handle: Long): Boolean

    @JvmStatic external fun textTrackCount(handle: Long): Int
    @JvmStatic external fun textTrackInfo(handle: Long, index: Int, ints: IntArray)
    @JvmStatic external fun textTrackString(handle: Long, index: Int, field: Int): ByteArray
    @JvmStatic external fun setTextTrackMode(handle: Long, index: Int, mode: Int)
    @JvmStatic external fun addTextTrack(handle: Long, kind: Int, label: ByteArray, language: ByteArray): Int
    @JvmStatic external fun addTextTrackFromUrl(
        handle: Long,
        kind: Int,
        url: ByteArray,
        label: ByteArray,
        language: ByteArray,
    ): Int

    @JvmStatic external fun removeTextTrack(handle: Long, index: Int)
    @JvmStatic external fun activeCueCount(handle: Long, index: Int): Int
    @JvmStatic external fun activeCue(
        handle: Long,
        index: Int,
        cue: Int,
        longs: LongArray,
        doubles: DoubleArray,
    ): ByteArray

    @JvmStatic external fun cueCount(handle: Long, index: Int): Int
    @JvmStatic external fun cueSizes(handle: Long, index: Int, cue: Int, sizes: IntArray)
    @JvmStatic external fun readCue(
        handle: Long,
        index: Int,
        cue: Int,
        longs: LongArray,
        doubles: DoubleArray,
        runLongs: LongArray,
        runDoubles: DoubleArray,
        dataCapacity: Int,
    ): ByteArray

    @JvmStatic external fun addCue(
        handle: Long,
        index: Int,
        longs: LongArray,
        doubles: DoubleArray,
        runLongs: LongArray,
        runDoubles: DoubleArray,
        data: ByteArray,
    ): LongArray

    @JvmStatic external fun addBitmapCue(
        handle: Long,
        index: Int,
        longs: LongArray,
        doubles: DoubleArray,
        rgba: ByteArray,
    ): LongArray

    @JvmStatic external fun removeCue(handle: Long, index: Int, id: Long)

    @JvmStatic external fun setStitchedAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
        flags: IntArray,
    ): Boolean

    @JvmStatic external fun setServerGuidedAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
        flags: IntArray,
    ): Boolean

    @JvmStatic external fun setClientSideAdBreaks(
        handle: Long,
        ids: ByteArray,
        idSizes: IntArray,
        values: DoubleArray,
    ): Boolean

    @JvmStatic external fun reportClientSideAdBreak(handle: Long, id: ByteArray, time: Double): Boolean
    @JvmStatic external fun endClientSideAdBreak(handle: Long)
    @JvmStatic external fun setAdTimeMapping(handle: Long, adapter: LuxAdTimeMappingAdapter?): Boolean
    @JvmStatic external fun adBreakCount(handle: Long): Int
    @JvmStatic external fun adBreak(handle: Long, index: Int, doubles: DoubleArray, flags: IntArray): ByteArray
    @JvmStatic external fun currentAdBreak(handle: Long, doubles: DoubleArray, flags: IntArray): ByteArray?
    @JvmStatic external fun getCurrentAdBreakTime(handle: Long): Double
    @JvmStatic external fun prepareLinearAd(handle: Long, url: ByteArray): Boolean
    @JvmStatic external fun startLinearAd(handle: Long, url: ByteArray, breakId: ByteArray): Boolean
    @JvmStatic external fun linearAd(handle: Long, prepared: Boolean, doubles: DoubleArray, ints: IntArray): Boolean
    @JvmStatic external fun setLinearAdPaused(handle: Long, paused: Boolean)
    @JvmStatic external fun setLinearAdBreakTime(handle: Long, seconds: Double)
    @JvmStatic external fun endLinearAd(handle: Long)
    @JvmStatic external fun canSkipAdBreak(handle: Long): Boolean
    @JvmStatic external fun skipAdBreak(handle: Long): Boolean
    @JvmStatic external fun setAdRestrictionsEnabled(handle: Long, enabled: Boolean)
    @JvmStatic external fun pollAdRestriction(handle: Long, ints: IntArray, doubles: DoubleArray): ByteArray?

    @JvmStatic external fun setTimedMetadataEnabled(handle: Long, enabled: Boolean)
    @JvmStatic external fun pollTimedMetadata(handle: Long, longs: LongArray, doubles: DoubleArray): ByteArray?
    @JvmStatic external fun takeCaptionFrame(handle: Long, longs: LongArray): ByteArray?
}
