package cat.lux.session

import cat.lux.core.LuxPlaybackState
import cat.lux.settings.LuxSettings

internal interface FocusRequester {
    fun request(): Boolean

    fun abandon()
}

internal class AudioFocusPolicy(
    private val target: SessionTarget,
    private val requester: FocusRequester,
) {
    private var registered = false
    private var held = false
    private var interrupted = false
    private var pauseRequestsAtInterruption = 0L

    fun onPlaybackState(state: LuxPlaybackState) {
        if (!managing()) {
            release()
            return
        }
        if (!state.paused) {
            interrupted = false
        }
        val audible = state.source.isNotEmpty() && !state.paused && !state.muted && state.volume > 0.0
        if (audible) {
            if (!held) {
                acquire()
            }
        } else if (!interrupted) {
            abandon()
        }
    }

    fun onLoss() {
        if (managing()) {
            pauseIfPlaying()
        }
        release()
    }

    fun onTransientLoss() {
        if (!managing()) {
            release()
            return
        }
        held = false
        if (target.isClosed || target.playbackState.value.paused) {
            return
        }
        interrupted = true
        pauseRequestsAtInterruption = target.pauseRequestCount + 1
        target.pause()
    }

    fun onGain() {
        if (!managing()) {
            release()
            return
        }
        held = registered
        val resume = interrupted
        interrupted = false
        if (target.isClosed || !target.playbackState.value.paused) {
            return
        }
        if (resume && pauseRequestsAtInterruption == target.pauseRequestCount &&
            target.setting(LuxSettings.AUDIO_RESUME_AFTER_INTERRUPTION)
        ) {
            target.play()
        } else {
            abandon()
        }
    }

    fun onBecomingNoisy() {
        if (target.isClosed || !target.setting(LuxSettings.AUDIO_PAUSE_ON_ROUTE_LOSS)) {
            return
        }
        interrupted = false
        pauseIfPlaying()
    }

    fun release() {
        interrupted = false
        abandon()
    }

    private fun managing(): Boolean = !target.isClosed && target.setting(LuxSettings.AUDIO_FOCUS_ENABLED)

    private fun acquire() {
        if (requester.request()) {
            registered = true
            held = true
        } else {
            target.pause()
        }
    }

    private fun abandon() {
        if (!registered) {
            return
        }
        registered = false
        held = false
        requester.abandon()
    }

    private fun pauseIfPlaying() {
        if (!target.isClosed && !target.playbackState.value.paused) {
            target.pause()
        }
    }
}
