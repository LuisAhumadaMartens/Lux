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

    @JvmStatic external fun create(listener: Runnable, headless: Boolean): Long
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
}
