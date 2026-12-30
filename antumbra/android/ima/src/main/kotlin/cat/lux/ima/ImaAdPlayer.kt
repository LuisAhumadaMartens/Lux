package cat.lux.ima

import com.google.ads.interactivemedia.v3.api.AdPodInfo
import com.google.ads.interactivemedia.v3.api.player.AdMediaInfo
import com.google.ads.interactivemedia.v3.api.player.VideoAdPlayer
import com.google.ads.interactivemedia.v3.api.player.VideoProgressUpdate

internal class ImaAdPlayer(
    private val pipeline: ImaPipeline,
    private val ticker: ImaTicker,
    private val breakId: (AdPodInfo?) -> String,
) : VideoAdPlayer {
    private class Ad(val info: AdMediaInfo, val pod: AdPodInfo?) {
        var loadedReported = false
        var refused = false
        var finished = false
        var paused = false
        var buffering = false
    }

    private val callbacks = linkedSetOf<VideoAdPlayer.VideoAdPlayerCallback>()
    private var preparing: Ad? = null
    private var active: Ad? = null
    private var breakBase = 0.0
    private var lastPosition = 0.0
    private var tickPending = false
    private var released = false

    override fun loadAd(info: AdMediaInfo, pod: AdPodInfo) {
        if (released) return
        val ad = Ad(info, pod)
        preparing = ad
        ad.refused = !pipeline.prepare(info.url)
        schedule()
    }

    override fun playAd(info: AdMediaInfo) {
        if (released) return
        val current = active
        if (current != null && current.info === info && !current.finished) {
            if (current.paused) {
                current.paused = false
                pipeline.setPaused(false)
                notifyCallbacks { it.onResume(info) }
            }
            return
        }
        val waiting = preparing?.takeIf { it.info === info }
        if (waiting != null) preparing = null
        val ad = Ad(info, waiting?.pod).also { it.loadedReported = waiting?.loadedReported == true }
        breakBase += lastPosition
        lastPosition = 0.0
        active = ad
        if (pipeline.start(info.url, breakId(ad.pod))) {
            pipeline.setPaused(false)
            notifyCallbacks { it.onPlay(info) }
        } else {
            ad.refused = true
        }
        schedule()
    }

    override fun pauseAd(info: AdMediaInfo) {
        if (released) return
        val ad = active ?: return
        if (ad.info !== info || ad.paused || ad.finished) return
        ad.paused = true
        pipeline.setPaused(true)
        notifyCallbacks { it.onPause(info) }
    }

    override fun stopAd(info: AdMediaInfo) {
        if (released) return
        if (active?.info === info) active?.finished = true
        if (preparing?.info === info) {
            preparing = null
            pipeline.discardPrepared()
        }
    }

    override fun release() {
        if (released) return
        released = true
        callbacks.clear()
        preparing = null
        endBreak()
        pipeline.discardPrepared()
    }

    override fun addCallback(callback: VideoAdPlayer.VideoAdPlayerCallback) {
        if (!released) callbacks.add(callback)
    }

    override fun removeCallback(callback: VideoAdPlayer.VideoAdPlayerCallback) {
        callbacks.remove(callback)
    }

    override fun getAdProgress(): VideoProgressUpdate {
        if (active?.finished != false) return VideoProgressUpdate.VIDEO_TIME_NOT_READY
        val state = pipeline.current ?: return VideoProgressUpdate.VIDEO_TIME_NOT_READY
        return progressOf(state.position, state.duration) ?: VideoProgressUpdate.VIDEO_TIME_NOT_READY
    }

    override fun getVolume(): Int = pipeline.volumePercent

    fun endBreak() {
        if (active != null) {
            active = null
            pipeline.end()
        }
        breakBase = 0.0
        lastPosition = 0.0
    }

    fun tick() {
        tickPending = false
        reportPreparing()
        reportActive()
        schedule()
    }

    private fun reportPreparing() {
        val ad = preparing ?: return
        if (ad.loadedReported) return
        val state = if (ad.refused) null else pipeline.prepared
        if (ad.refused || state != null && state.vastError != 0) {
            preparing = null
            notifyCallbacks { it.onError(ad.info) }
        } else if (state != null && state.readyState >= HAVE_METADATA) {
            ad.loadedReported = true
            notifyCallbacks { it.onLoaded(ad.info) }
        }
    }

    private fun reportActive() {
        val ad = active?.takeUnless { it.finished } ?: return
        val state = if (ad.refused) null else pipeline.current
        if (ad.refused || state != null && state.vastError != 0) {
            ad.finished = true
            notifyCallbacks { it.onError(ad.info) }
            return
        }
        if (state == null) {
            ad.finished = true
            return
        }
        lastPosition = state.position
        pipeline.setBreakTime(breakBase + state.position)
        if (!ad.loadedReported && state.readyState >= HAVE_METADATA) {
            ad.loadedReported = true
            notifyCallbacks { it.onLoaded(ad.info) }
        }
        val progress = progressOf(state.position, state.duration)
        if (state.complete) {
            ad.finished = true
            if (progress != null) notifyCallbacks { it.onAdProgress(ad.info, progress) }
            notifyCallbacks { it.onEnded(ad.info) }
            return
        }
        if (ad.paused) return
        val starved = state.readyState < HAVE_FUTURE_DATA
        if (starved && !ad.buffering) notifyCallbacks { it.onBuffering(ad.info) }
        ad.buffering = starved
        if (progress != null) notifyCallbacks { it.onAdProgress(ad.info, progress) }
    }

    private fun progressOf(position: Double, duration: Double?): VideoProgressUpdate? {
        if (duration == null || !duration.isFinite() || duration <= 0.0) return null
        return VideoProgressUpdate(millisOf(position), millisOf(duration))
    }

    private fun schedule() {
        val waiting = preparing?.loadedReported == false || active?.finished == false
        if (!waiting || tickPending) return
        tickPending = true
        ticker.post(::tick)
    }

    private inline fun notifyCallbacks(action: (VideoAdPlayer.VideoAdPlayerCallback) -> Unit) {
        for (callback in callbacks.toList()) {
            if (released) return
            action(callback)
        }
    }

    private companion object {
        private const val HAVE_METADATA = 1
        private const val HAVE_FUTURE_DATA = 3
    }
}

internal fun millisOf(seconds: Double): Long = (seconds * MILLIS_PER_SECOND).toLong()

private const val MILLIS_PER_SECOND = 1000.0
