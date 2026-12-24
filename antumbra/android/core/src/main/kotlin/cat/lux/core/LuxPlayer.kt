package cat.lux.core

import android.os.Looper
import cat.lux.ErrorCode
import cat.lux.LuxEvent
import cat.lux.LuxEventType
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext

public class LuxPlayer internal constructor(
    private val bindings: LuxBindings,
    private val scheduler: LuxScheduler,
    headless: Boolean,
    private val pumpIntervalMillis: Long,
) : AutoCloseable {
    @JvmOverloads
    public constructor(
        looper: Looper = Looper.getMainLooper(),
        headless: Boolean = false,
        pumpIntervalMillis: Long = DEFAULT_PUMP_INTERVAL_MILLIS,
    ) : this(NativeBindings, LooperScheduler(looper), headless, pumpIntervalMillis)

    private val wakeScheduled = AtomicBoolean(false)
    private val entryLongs = LongArray(ENTRY_LONG_COUNT)
    private val entryDoubles = DoubleArray(ENTRY_DOUBLE_COUNT)
    private var handle: Long = 0
    private var draining = false
    private var preparation: CompletableDeferred<Unit>? = null
    private val playRequests = mutableMapOf<Long, CompletableDeferred<LuxPlayResult>>()
    private var nextPlayRequest = FIRST_INTERNAL_PLAY_REQUEST

    public var listener: LuxPlayerListener? = null

    public var pauseRequestCount: Long = 0
        private set

    internal var ui: LuxUi? = null

    internal val nativeHandle: Long
        get() = live()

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
                scheduler.postDelayed(this, pumpIntervalMillis)
            }
        }
    }

    init {
        require(pumpIntervalMillis > 0) { "pumpIntervalMillis must be positive" }
        check(scheduler.isCurrent()) { "A LuxPlayer must be created on its looper thread" }
        handle = bindings.create({ wake() }, headless)
        scheduler.postDelayed(pumpRunnable, pumpIntervalMillis)
    }

    private val mutablePlaybackState = MutableStateFlow(readPlaybackState())
    private val mutableTimeline = MutableStateFlow(readTimeline())
    private val mutableEvents = MutableSharedFlow<LuxQueueEntry.Event>(extraBufferCapacity = Int.MAX_VALUE)

    public val playbackState: StateFlow<LuxPlaybackState> = mutablePlaybackState.asStateFlow()

    public val timeline: StateFlow<LuxTimeline> = mutableTimeline.asStateFlow()

    public val events: SharedFlow<LuxQueueEntry.Event> = mutableEvents.asSharedFlow()

    public val isClosed: Boolean
        get() = handle == 0L

    public var source: String
        get() = bindings.getSource(live()).text()
        set(value) {
            bindings.setSource(live(), value.utf8())
            pauseRequestCount++
            supersedePreparation()
            refresh()
        }

    public var autoplay: Boolean
        get() = bindings.getAutoplay(live())
        set(value) = update { bindings.setAutoplay(live(), value) }

    public var loop: Boolean
        get() = bindings.getLoop(live())
        set(value) = update { bindings.setLoop(live(), value) }

    public var muted: Boolean
        get() = bindings.getMuted(live())
        set(value) = update { bindings.setMuted(live(), value) }

    public var preservesPitch: Boolean
        get() = bindings.getPreservesPitch(live())
        set(value) = bindings.setPreservesPitch(live(), value)

    public var volume: Double
        get() = bindings.getVolume(live())
        set(value) = update { bindings.setVolume(live(), value) }

    public var playbackRate: Double
        get() = bindings.getPlaybackRate(live())
        set(value) = update { bindings.setPlaybackRate(live(), value) }

    public var defaultPlaybackRate: Double
        get() = bindings.getDefaultPlaybackRate(live())
        set(value) = bindings.setDefaultPlaybackRate(live(), value)

    public var currentTime: Double
        get() = bindings.getCurrentTime(live())
        set(value) = update { bindings.setCurrentTime(live(), value) }

    public var preload: LuxPreload
        get() = LuxPreload.fromValue(bindings.getPreload(live()))
        set(value) = bindings.setPreload(live(), value.value)

    public val paused: Boolean
        get() = bindings.getPaused(live())

    public val ended: Boolean
        get() = bindings.getEnded(live())

    public val seeking: Boolean
        get() = bindings.getSeeking(live())

    public val duration: Double
        get() = bindings.getDuration(live())

    public val contentTime: Double
        get() = bindings.getContentTime(live())

    public val readyState: Int
        get() = bindings.getReadyState(live())

    public val networkState: Int
        get() = bindings.getNetworkState(live())

    public val buffered: List<LuxTimeRange>
        get() = timeRanges(TIME_RANGES_BUFFERED)

    public val seekable: List<LuxTimeRange>
        get() = timeRanges(TIME_RANGES_SEEKABLE)

    public val startDateMillis: Long?
        get() = bindings.getStartDate(live()).optionalLong()

    public val isAtLiveEdge: Boolean
        get() = bindings.isAtLiveEdge(live())

    public val liveLatency: Double?
        get() = bindings.getLiveLatency(live()).takeUnless { it.isNaN() }

    public val targetLatency: Double?
        get() = bindings.getTargetLatency(live()).takeUnless { it.isNaN() }

    public val error: LuxPlayerError?
        get() {
            val code = IntArray(1)
            val message = bindings.getError(live(), code).text()
            return if (code[0] == 0) null else LuxPlayerError(code[0], message)
        }

    public val statistics: LuxStatistics
        get() {
            val longs = LongArray(STATISTICS_LONG_COUNT)
            val doubles = DoubleArray(STATISTICS_DOUBLE_COUNT)
            bindings.getStatistics(live(), longs, doubles)
            return LuxStatistics(longs, doubles)
        }

    public fun load() {
        bindings.load(live())
        pauseRequestCount++
        supersedePreparation()
        refresh()
    }

    public fun play(): Unit = update { bindings.play(live()) }

    public fun play(requestId: Long) {
        require(requestId < FIRST_INTERNAL_PLAY_REQUEST) { "requestId must be below 2^62" }
        submitPlay(requestId)
    }

    public fun pause(): Unit = update {
        bindings.pause(live())
        pauseRequestCount++
    }

    public fun fastSeek(seconds: Double): Unit = update { bindings.fastSeek(live(), seconds) }

    public suspend fun prepare(source: String) {
        require(source.isNotEmpty()) { "source must not be empty" }
        withContext(scheduler.dispatcher) {
            this@LuxPlayer.source = source
            load()
            val outcome = CompletableDeferred<Unit>()
            preparation = outcome
            try {
                outcome.await()
            } finally {
                if (preparation === outcome) {
                    preparation = null
                }
            }
        }
    }

    public suspend fun awaitPlay() {
        withContext(scheduler.dispatcher) {
            val requestId = nextPlayRequest++
            val outcome = CompletableDeferred<LuxPlayResult>()
            playRequests[requestId] = outcome
            val result =
                try {
                    submitPlay(requestId)
                    outcome.await()
                } finally {
                    playRequests.remove(requestId)
                }
            if (result != LuxPlayResult.Ok) {
                throw LuxPlayException(result)
            }
        }
    }

    public fun canPlayType(type: String): LuxCanPlayType =
        LuxCanPlayType.fromValue(bindings.canPlayType(live(), type.utf8()))

    public fun seekToLive(): Boolean = bindings.seekToLive(live()).also { refresh() }

    public fun seekToContentTime(seconds: Double): Boolean =
        bindings.seekToContentTime(live(), seconds).also { refresh() }

    public fun dateAtMillis(seconds: Double): Long? = bindings.dateAt(live(), seconds).optionalLong()

    public fun getSetting(key: String): String = bindings.settingsGet(live(), key.utf8()).text()

    public fun setSetting(key: String, value: String): Unit =
        bindings.settingsSet(live(), key.utf8(), value.utf8())

    public fun setAppSetting(key: String, value: String): Unit =
        bindings.settingsSetApp(live(), key.utf8(), value.utf8())

    public fun resetUserSetting(key: String): Unit = bindings.settingsResetUser(live(), key.utf8())

    public fun <T : Any> getSetting(key: LuxSettingKey<T>): T = key.decode(getSetting(key.name))

    public fun <T : Any> setSetting(key: LuxSettingKey<T>, value: T): Unit =
        setSetting(key.name, key.encode(value))

    public fun <T : Any> setAppSetting(key: LuxSettingKey<T>, value: T): Unit =
        setAppSetting(key.name, key.encode(value))

    public fun resetUserSetting(key: LuxSettingKey<*>): Unit = resetUserSetting(key.name)

    internal fun pollEntry(): LuxQueueEntry? {
        val detail = bindings.pollEntry(live(), entryLongs, entryDoubles) ?: return null
        return entryFrom(detail.text())
    }

    internal fun drain() {
        if (handle == 0L || draining) {
            return
        }
        draining = true
        try {
            while (handle != 0L) {
                val entry = pollEntry() ?: break
                deliver(entry)
            }
        } finally {
            draining = false
        }
        ui?.update()
    }

    internal fun runOnLooper(task: () -> Unit) {
        if (scheduler.isCurrent()) {
            task()
        } else {
            scheduler.post { task() }
        }
    }

    override fun close() {
        if (handle == 0L) {
            return
        }
        check(scheduler.isCurrent()) { "A LuxPlayer must be closed on its looper thread" }
        scheduler.remove(pumpRunnable)
        scheduler.remove(drainRunnable)
        val closing = handle
        handle = 0
        listener = null
        ui?.release()
        bindings.destroy(closing)
        val reason = CancellationException("The LuxPlayer was closed")
        preparation?.cancel(reason)
        preparation = null
        val pending = playRequests.values.toList()
        playRequests.clear()
        pending.forEach { it.cancel(reason) }
    }

    private fun submitPlay(requestId: Long): Unit = update { bindings.playWithId(live(), requestId) }

    private fun deliver(entry: LuxQueueEntry) {
        val awaited = preparation
        refresh()
        when (entry) {
            is LuxQueueEntry.Event -> {
                settlePreparation(awaited, entry.event)
                mutableEvents.tryEmit(entry)
            }
            is LuxQueueEntry.PlayResult -> playRequests.remove(entry.requestId.toLong())?.complete(entry.result)
        }
        listener?.onEntry(entry)
    }

    private fun settlePreparation(awaited: CompletableDeferred<Unit>?, event: LuxEvent) {
        val pending = awaited?.takeIf { it === preparation } ?: return
        when (event.type) {
            LuxEventType.LoadedMetadata -> {
                preparation = null
                pending.complete(Unit)
            }
            LuxEventType.Error -> {
                preparation = null
                pending.completeExceptionally(LuxPlaybackException(error))
            }
            else -> Unit
        }
    }

    private fun supersedePreparation() {
        val pending = preparation ?: return
        preparation = null
        pending.cancel(CancellationException("A new load replaced this one"))
    }

    private inline fun update(change: () -> Unit) {
        change()
        refresh()
    }

    private fun refresh() {
        if (handle == 0L) {
            return
        }
        mutablePlaybackState.value = readPlaybackState()
        if (handle != 0L) {
            mutableTimeline.value = readTimeline()
        }
    }

    private fun readPlaybackState(): LuxPlaybackState =
        LuxPlaybackState(
            source = source,
            paused = paused,
            ended = ended,
            seeking = seeking,
            readyState = readyState,
            networkState = networkState,
            autoplay = autoplay,
            loop = loop,
            muted = muted,
            volume = volume,
            playbackRate = playbackRate,
            error = error,
        )

    private fun readTimeline(): LuxTimeline =
        LuxTimeline(currentTime, duration, buffered, seekable)

    private fun wake() {
        if (wakeScheduled.compareAndSet(false, true)) {
            scheduler.post(drainRunnable)
        }
    }

    private fun live(): Long {
        check(handle != 0L) { "The LuxPlayer is closed" }
        return handle
    }

    private fun timeRanges(kind: Int): List<LuxTimeRange> {
        val player = live()
        return List(bindings.timeRangeCount(player, kind)) { index ->
            val range = bindings.timeRange(player, kind, index)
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
        private const val DEFAULT_PUMP_INTERVAL_MILLIS = 16L
        private const val ENTRY_LONG_COUNT = 6
        private const val ENTRY_DOUBLE_COUNT = 2
        private const val STATISTICS_LONG_COUNT = 11
        private const val STATISTICS_DOUBLE_COUNT = 7
        private const val TIME_RANGES_BUFFERED = 0
        private const val TIME_RANGES_SEEKABLE = 1
        private const val QUEUE_PLAY_RESULT = 1L
        private const val FIRST_INTERNAL_PLAY_REQUEST = 1L shl 62
    }
}

public fun interface LuxPlayerListener {
    public fun onEntry(entry: LuxQueueEntry)
}

public sealed interface LuxQueueEntry {
    public data class Event(val event: LuxEvent, val detail: String) : LuxQueueEntry

    public data class PlayResult(val requestId: ULong, val result: LuxPlayResult) : LuxQueueEntry
}

public enum class LuxPlayResult(public val value: Int) {
    Ok(0),
    NotAllowed(1),
    NotSupported(2),
    Abort(3);

    internal companion object {
        fun fromValue(value: Int): LuxPlayResult? = entries.firstOrNull { it.value == value }
    }
}

public enum class LuxPreload(public val value: Int) {
    None(0),
    Metadata(1),
    Auto(2);

    internal companion object {
        fun fromValue(value: Int): LuxPreload =
            entries.firstOrNull { it.value == value } ?: throw LuxException(LUX_STATUS_INVALID_ARGUMENT)
    }
}

public enum class LuxCanPlayType(public val value: Int) {
    None(0),
    Maybe(1),
    Probably(2);

    internal companion object {
        fun fromValue(value: Int): LuxCanPlayType =
            entries.firstOrNull { it.value == value } ?: throw LuxException(LUX_STATUS_INVALID_ARGUMENT)
    }
}

public data class LuxTimeRange(val start: Double, val end: Double)

public enum class LuxMediaErrorCode(public val value: Int) {
    Aborted(1),
    Network(2),
    Decode(3),
    SourceNotSupported(4),
}

public data class LuxPlayerError(val rawCode: Int, val message: String) {
    public val code: LuxMediaErrorCode?
        get() = LuxMediaErrorCode.entries.firstOrNull { it.value == rawCode }

    public val detail: ErrorCode?
        get() {
            val number = catalogueCode.find(message)?.groupValues?.get(1)?.toInt()
            return ErrorCode.entries.firstOrNull { it.code == number }
        }
}

private val catalogueCode = Regex("^LUX-([0-9]{4})")

internal const val LUX_STATUS_INVALID_ARGUMENT = 1

internal fun String.utf8(): ByteArray = toByteArray(Charsets.UTF_8)

internal fun ByteArray.text(): String = String(this, Charsets.UTF_8)
