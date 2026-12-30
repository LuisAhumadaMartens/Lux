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

internal class LuxPlayerPipeline(private val player: LuxPlayer) : ImaPipeline {
    override fun prepare(url: String): Boolean = !player.isClosed && player.prepareLinearAd(url)

    override fun discardPrepared() {
        if (!player.isClosed) player.discardPreparedLinearAd()
    }

    override val prepared: LuxLinearAd?
        get() = if (player.isClosed) null else player.preparedLinearAd

    override fun start(url: String, breakId: String): Boolean =
        !player.isClosed && player.startLinearAd(url, breakId)

    override val current: LuxLinearAd?
        get() = if (player.isClosed) null else player.linearAd

    override fun setPaused(paused: Boolean) {
        if (!player.isClosed) player.setLinearAdPaused(paused)
    }

    override fun setBreakTime(seconds: Double) {
        if (!player.isClosed) player.setLinearAdBreakTime(seconds)
    }

    override fun end() {
        if (!player.isClosed) player.endLinearAd()
    }

    override val volumePercent: Int
        get() =
            if (player.isClosed || player.muted) 0 else (player.volume * PERCENT).roundToInt()

    private companion object {
        private const val PERCENT = 100
    }
}
