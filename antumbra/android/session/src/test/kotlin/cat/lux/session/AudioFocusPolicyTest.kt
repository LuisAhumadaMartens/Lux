package cat.lux.session

import cat.lux.settings.LuxSettings
import org.junit.Assert.assertEquals
import org.junit.Test

class AudioFocusPolicyTest {
    private class FakeFocus : FocusRequester {
        val calls = mutableListOf<String>()
        var granted = true

        override fun request(): Boolean {
            calls.add("request")
            return granted
        }

        override fun abandon() {
            calls.add("abandon")
        }
    }

    private val target = FakeTarget()
    private val focus = FakeFocus()
    private val policy = AudioFocusPolicy(target, focus).also { target.observer = it::onPlaybackState }

    private fun startPlaying() {
        target.play()
        target.calls.clear()
    }

    @Test
    fun playingRequestsFocusOnceAndPausingAbandonsIt() {
        startPlaying()
        target.update(state(paused = false, readyState = 2))
        target.pause()

        assertEquals(listOf("request", "abandon"), focus.calls)
    }

    @Test
    fun playingWithoutASourceLeavesOtherAudioAlone() {
        target.update(state(source = "", paused = false))

        assertEquals(emptyList<String>(), focus.calls)
    }

    @Test
    fun disablingFocusStopsItActingOnTheNextChange() {
        startPlaying()

        target.set(LuxSettings.AUDIO_FOCUS_ENABLED, false)
        policy.onTransientLoss()
        policy.onLoss()
        policy.onGain()

        assertEquals(emptyList<String>(), target.calls)
        assertEquals(listOf("request", "abandon"), focus.calls)
    }

    @Test
    fun aDeniedRequestPauses() {
        focus.granted = false

        target.play()

        assertEquals(listOf("play", "pause"), target.calls)
        assertEquals(listOf("request"), focus.calls)
    }

    @Test
    fun mutedPlaybackLeavesOtherAudioAlone() {
        target.update(state(paused = false, muted = true))
        target.update(state(paused = false, volume = 0.0))
        assertEquals(emptyList<String>(), focus.calls)

        target.update(state(paused = false))
        target.update(state(paused = false, muted = true))

        assertEquals(listOf("request", "abandon"), focus.calls)
    }

    @Test
    fun aTransientLossPausesAndTheGainResumes() {
        startPlaying()

        policy.onTransientLoss()
        policy.onGain()

        assertEquals(listOf("pause", "play"), target.calls)
        assertEquals(listOf("request"), focus.calls)
    }

    @Test
    fun aPauseDuringTheInterruptionWins() {
        startPlaying()

        policy.onTransientLoss()
        target.pause()
        policy.onGain()

        assertEquals(listOf("pause", "pause"), target.calls)
        assertEquals(listOf("request", "abandon"), focus.calls)
    }

    @Test
    fun aPauseMadeWhileTheInterruptionIsPublishedWins() {
        startPlaying()
        var repeated = false
        target.observer = { state ->
            policy.onPlaybackState(state)
            if (state.paused && !repeated) {
                repeated = true
                target.pause()
            }
        }

        policy.onTransientLoss()
        policy.onGain()

        assertEquals(listOf("pause", "pause"), target.calls)
    }

    @Test
    fun playingDuringTheInterruptionClearsThePendingResume() {
        startPlaying()

        policy.onTransientLoss()
        target.play()
        target.pause()
        policy.onGain()

        assertEquals(listOf("pause", "play", "pause"), target.calls)
        assertEquals(listOf("request", "request", "abandon"), focus.calls)
    }

    @Test
    fun theSettingStopsTheResume() {
        target.set(LuxSettings.AUDIO_RESUME_AFTER_INTERRUPTION, false)
        startPlaying()

        policy.onTransientLoss()
        policy.onGain()

        assertEquals(listOf("pause"), target.calls)
        assertEquals(listOf("request", "abandon"), focus.calls)
    }

    @Test
    fun aPermanentLossPausesForGood() {
        startPlaying()

        policy.onLoss()
        policy.onGain()

        assertEquals(listOf("pause"), target.calls)
        assertEquals(listOf("request", "abandon"), focus.calls)
    }

    @Test
    fun aLossWhilePausedDoesNothing() {
        policy.onTransientLoss()
        policy.onGain()
        policy.onLoss()

        assertEquals(emptyList<String>(), target.calls)
        assertEquals(emptyList<String>(), focus.calls)
    }

    @Test
    fun unpluggingHeadphonesPausesAndCancelsAResume() {
        startPlaying()

        policy.onTransientLoss()
        policy.onBecomingNoisy()
        policy.onGain()

        assertEquals(listOf("pause"), target.calls)
    }

    @Test
    fun unpluggingHeadphonesPausesUnlessTheSettingIsOff() {
        startPlaying()
        target.set(LuxSettings.AUDIO_PAUSE_ON_ROUTE_LOSS, false)
        policy.onBecomingNoisy()
        assertEquals(emptyList<String>(), target.calls)

        target.set(LuxSettings.AUDIO_PAUSE_ON_ROUTE_LOSS, true)
        policy.onBecomingNoisy()

        assertEquals(listOf("pause"), target.calls)
    }

    @Test
    fun aDisabledPolicyNeverRequestsAndGivesBackWhatItHeld() {
        startPlaying()
        target.set(LuxSettings.AUDIO_FOCUS_ENABLED, false)
        target.update(state(paused = false, readyState = 3))
        target.pause()
        target.play()

        assertEquals(listOf("request", "abandon"), focus.calls)
    }

    @Test
    fun aClosedPlayerGivesBackFocusAndIsNotTouched() {
        startPlaying()
        target.isClosed = true

        policy.onTransientLoss()
        policy.onBecomingNoisy()
        target.update(state(paused = false))

        assertEquals(emptyList<String>(), target.calls)
        assertEquals(listOf("request", "abandon"), focus.calls)
    }
}
