package cat.lux.ima

import cat.lux.core.LuxLinearAd
import cat.lux.core.LuxPlayer
import kotlin.math.roundToInt

internal interface ImaPipeline {
    fun prepare(url: String): Boolean

    fun discardPrepared()

    val prepared: LuxLinearAd?

    fun start(url: String, breakId: String): Boolean

    val current: LuxLinearAd?

    fun setPaused(paused: Boolean)

    fun setBreakTime(seconds: Double)

    fun end()

    val volumePercent: Int
}

internal fun interface ImaTicker {
    fun post(task: () -> Unit)
}

internal class LuxPlayerPipeline(
    private val player: LuxPlayer,
    private val loadGeneration: Long,
) : ImaPipeline {
    private val isCurrentLoad: Boolean
        get() = !player.isClosed && player.loadGeneration == loadGeneration

    override fun prepare(url: String): Boolean = isCurrentLoad && player.prepareLinearAd(url)

    override fun discardPrepared() {
        if (isCurrentLoad) player.discardPreparedLinearAd()
    }

    override val prepared: LuxLinearAd?
        get() = if (!isCurrentLoad) null else player.preparedLinearAd

    override fun start(url: String, breakId: String): Boolean =
        isCurrentLoad && player.startLinearAd(url, breakId)

    override val current: LuxLinearAd?
        get() = if (!isCurrentLoad) null else player.linearAd

    override fun setPaused(paused: Boolean) {
        if (isCurrentLoad) player.setLinearAdPaused(paused)
    }

    override fun setBreakTime(seconds: Double) {
        if (isCurrentLoad) player.setLinearAdBreakTime(seconds)
    }

    override fun end() {
        if (isCurrentLoad) player.endLinearAd()
    }

    override val volumePercent: Int
        get() =
            if (!isCurrentLoad || player.muted) 0 else (player.volume * PERCENT).roundToInt()

    private companion object {
        private const val PERCENT = 100
    }
}
