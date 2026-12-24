package cat.lux.core

import android.os.Handler
import android.os.Looper
import cat.lux.ErrorCode
import cat.lux.LuxEvent
import cat.lux.LuxEventType
import java.util.concurrent.atomic.AtomicBoolean

class LuxPlayer(
    looper: Looper = Looper.getMainLooper(),
    headless: Boolean = false,
    private val pumpIntervalMillis: Long = DEFAULT_PUMP_INTERVAL_MILLIS,
) : AutoCloseable {
    private val handler = Handler(looper)
    private val wakeScheduled = AtomicBoolean(false)
    private val entryLongs = LongArray(ENTRY_LONG_COUNT)
    private val entryDoubles = DoubleArray(ENTRY_DOUBLE_COUNT)
    private var handle: Long = 0
    private var draining = false

    var listener: LuxPlayerListener? = null

    private val drainRunnable = Runnable {
        wakeScheduled.set(false)
        drain()
    }

    private val pumpRunnable = object : Runnable {
        override fun run() {
            if (handle == 0L) {
                return
            }
            drain()
            if (handle != 0L) {
                handler.postDelayed(this, pumpIntervalMillis)
            }
        }
    }

    init {
        require(pumpIntervalMillis > 0) { "pumpIntervalMillis must be positive" }
        check(Looper.myLooper() === looper) { "A LuxPlayer must be created on its looper thread" }
        handle = LuxNative.create({ wake() }, headless)
        handler.postDelayed(pumpRunnable, pumpIntervalMillis)
    }

    val isClosed: Boolean
        get() = handle == 0L

    var source: String
        get() = LuxNative.getSource(live()).text()
        set(value) = LuxNative.setSource(live(), value.utf8())

    var autoplay: Boolean
        get() = LuxNative.getAutoplay(live())
        set(value) = LuxNative.setAutoplay(live(), value)

    var loop: Boolean
        get() = LuxNative.getLoop(live())
        set(value) = LuxNative.setLoop(live(), value)

    var muted: Boolean
        get() = LuxNative.getMuted(live())
        set(value) = LuxNative.setMuted(live(), value)

    var preservesPitch: Boolean
        get() = LuxNative.getPreservesPitch(live())
        set(value) = LuxNative.setPreservesPitch(live(), value)

    var volume: Double
        get() = LuxNative.getVolume(live())
        set(value) = LuxNative.setVolume(live(), value)

    var playbackRate: Double
        get() = LuxNative.getPlaybackRate(live())
        set(value) = LuxNative.setPlaybackRate(live(), value)

    var defaultPlaybackRate: Double
        get() = LuxNative.getDefaultPlaybackRate(live())
        set(value) = LuxNative.setDefaultPlaybackRate(live(), value)

    var currentTime: Double
        get() = LuxNative.getCurrentTime(live())
        set(value) = LuxNative.setCurrentTime(live(), value)

    var preload: LuxPreload
        get() = LuxPreload.fromValue(LuxNative.getPreload(live()))
        set(value) = LuxNative.setPreload(live(), value.value)

    val paused: Boolean
        get() = LuxNative.getPaused(live())

    val ended: Boolean
        get() = LuxNative.getEnded(live())

    val seeking: Boolean
        get() = LuxNative.getSeeking(live())

    val duration: Double
        get() = LuxNative.getDuration(live())

    val contentTime: Double
        get() = LuxNative.getContentTime(live())

    val readyState: Int
        get() = LuxNative.getReadyState(live())

    val networkState: Int
        get() = LuxNative.getNetworkState(live())

    val buffered: List<LuxTimeRange>
        get() = timeRanges(TIME_RANGES_BUFFERED)

    val seekable: List<LuxTimeRange>
        get() = timeRanges(TIME_RANGES_SEEKABLE)

    val startDateMillis: Long?
        get() = LuxNative.getStartDate(live()).optionalLong()

    val isAtLiveEdge: Boolean
        get() = LuxNative.isAtLiveEdge(live())

    val liveLatency: Double?
        get() = LuxNative.getLiveLatency(live()).takeUnless { it.isNaN() }

    val targetLatency: Double?
        get() = LuxNative.getTargetLatency(live()).takeUnless { it.isNaN() }

    val error: LuxPlayerError?
        get() {
            val code = IntArray(1)
            val message = LuxNative.getError(live(), code).text()
            return if (code[0] == 0) null else LuxPlayerError(code[0], message)
        }

    val statistics: LuxStatistics
        get() {
            val longs = LongArray(STATISTICS_LONG_COUNT)
            val doubles = DoubleArray(STATISTICS_DOUBLE_COUNT)
            LuxNative.getStatistics(live(), longs, doubles)
            return LuxStatistics(longs, doubles)
        }

    fun load() = LuxNative.load(live())

    fun play() = LuxNative.play(live())

    fun play(requestId: Long) = LuxNative.playWithId(live(), requestId)

    fun pause() = LuxNative.pause(live())

    fun fastSeek(seconds: Double) = LuxNative.fastSeek(live(), seconds)

    fun canPlayType(type: String): LuxCanPlayType =
        LuxCanPlayType.fromValue(LuxNative.canPlayType(live(), type.utf8()))

    fun seekToLive(): Boolean = LuxNative.seekToLive(live())

    fun seekToContentTime(seconds: Double): Boolean = LuxNative.seekToContentTime(live(), seconds)

    fun dateAtMillis(seconds: Double): Long? = LuxNative.dateAt(live(), seconds).optionalLong()

    fun getSetting(key: String): String = LuxNative.settingsGet(live(), key.utf8()).text()

    fun setSetting(key: String, value: String) =
        LuxNative.settingsSet(live(), key.utf8(), value.utf8())

    fun setAppSetting(key: String, value: String) =
        LuxNative.settingsSetApp(live(), key.utf8(), value.utf8())

    fun resetUserSetting(key: String) = LuxNative.settingsResetUser(live(), key.utf8())

    fun pollEntry(): LuxQueueEntry? {
        val detail = LuxNative.pollEntry(live(), entryLongs, entryDoubles) ?: return null
        return entryFrom(detail.text())
    }

    fun drain() {
        if (handle == 0L || draining) {
            return
        }
        draining = true
        try {
            while (handle != 0L) {
                val entry = pollEntry() ?: break
                listener?.onEntry(entry)
            }
        } finally {
            draining = false
        }
    }

    override fun close() {
        if (handle == 0L) {
            return
        }
        check(Looper.myLooper() === handler.looper) { "A LuxPlayer must be closed on its looper thread" }
        handler.removeCallbacks(pumpRunnable)
        handler.removeCallbacks(drainRunnable)
        val closing = handle
        handle = 0
        listener = null
        LuxNative.destroy(closing)
    }

    private fun wake() {
        if (wakeScheduled.compareAndSet(false, true)) {
            handler.post(drainRunnable)
        }
    }

    private fun live(): Long {
        check(handle != 0L) { "The LuxPlayer is closed" }
        return handle
    }

    private fun timeRanges(kind: Int): List<LuxTimeRange> {
        val player = live()
        return List(LuxNative.timeRangeCount(player, kind)) { index ->
            val range = LuxNative.timeRange(player, kind, index)
            LuxTimeRange(range[0], range[1])
        }
    }

    private fun entryFrom(detail: String): LuxQueueEntry? {
        if (entryLongs[0] == QUEUE_PLAY_RESULT) {
            val result = LuxPlayResult.fromValue(entryLongs[5].toInt()) ?: return null
            return LuxQueueEntry.PlayResult(entryLongs[4].toULong(), result)
        }
        val type: LuxEventType = LuxEvents.type(entryLongs[1].toInt()) ?: return null
        val event: LuxEvent =
            LuxEvents.create(
                type,
                entryLongs[2].toULong(),
                entryDoubles[0],
                entryDoubles[1],
                entryLongs[3].toUInt(),
            )
        return LuxQueueEntry.Event(event, detail)
    }

    private fun LongArray.optionalLong(): Long? = if (this[0] != 0L) this[1] else null

    private companion object {
        const val DEFAULT_PUMP_INTERVAL_MILLIS = 16L
        const val ENTRY_LONG_COUNT = 6
        const val ENTRY_DOUBLE_COUNT = 2
        const val STATISTICS_LONG_COUNT = 11
        const val STATISTICS_DOUBLE_COUNT = 7
        const val TIME_RANGES_BUFFERED = 0
        const val TIME_RANGES_SEEKABLE = 1
        const val QUEUE_PLAY_RESULT = 1L
    }
}

fun interface LuxPlayerListener {
    fun onEntry(entry: LuxQueueEntry)
}

sealed interface LuxQueueEntry {
    data class Event(val event: LuxEvent, val detail: String) : LuxQueueEntry

    data class PlayResult(val requestId: ULong, val result: LuxPlayResult) : LuxQueueEntry
}

enum class LuxPlayResult(val value: Int) {
    Ok(0),
    NotAllowed(1),
    NotSupported(2),
    Abort(3);

    internal companion object {
        fun fromValue(value: Int): LuxPlayResult? = entries.firstOrNull { it.value == value }
    }
}

enum class LuxPreload(val value: Int) {
    None(0),
    Metadata(1),
    Auto(2);

    internal companion object {
        fun fromValue(value: Int): LuxPreload =
            entries.firstOrNull { it.value == value } ?: throw LuxException(LUX_STATUS_INVALID_ARGUMENT)
    }
}

enum class LuxCanPlayType(val value: Int) {
    None(0),
    Maybe(1),
    Probably(2);

    internal companion object {
        fun fromValue(value: Int): LuxCanPlayType =
            entries.firstOrNull { it.value == value } ?: throw LuxException(LUX_STATUS_INVALID_ARGUMENT)
    }
}

data class LuxTimeRange(val start: Double, val end: Double)

enum class LuxMediaErrorCode(val value: Int) {
    Aborted(1),
    Network(2),
    Decode(3),
    SourceNotSupported(4),
}

data class LuxPlayerError(val rawCode: Int, val message: String) {
    val code: LuxMediaErrorCode?
        get() = LuxMediaErrorCode.entries.firstOrNull { it.value == rawCode }

    val detail: ErrorCode?
        get() {
            val number = catalogueCode.find(message)?.groupValues?.get(1)?.toInt()
            return ErrorCode.entries.firstOrNull { it.code == number }
        }
}

private val catalogueCode = Regex("^LUX-([0-9]{4})")

internal const val LUX_STATUS_INVALID_ARGUMENT = 1

internal fun String.utf8(): ByteArray = toByteArray(Charsets.UTF_8)

internal fun ByteArray.text(): String = String(this, Charsets.UTF_8)
