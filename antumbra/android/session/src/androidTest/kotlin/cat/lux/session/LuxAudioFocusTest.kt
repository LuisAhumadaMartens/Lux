package cat.lux.session

import android.content.Context
import android.content.Intent
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.Looper
import androidx.test.core.app.ActivityScenario
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxAudioFocusTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val manager = context.getSystemService(AudioManager::class.java)

    private fun awaitPaused(target: RecordingTarget, paused: Boolean) {
        runBlocking {
            withTimeout(TimeUnit.SECONDS.toMillis(TIMEOUT_SECONDS)) {
                target.playbackState.first { it.paused == paused }
            }
        }
    }

    private fun withPlayingTarget(block: (RecordingTarget, LuxAudioFocus) -> Unit) {
        ActivityScenario.launch(TestActivity::class.java).use {
            val target = RecordingTarget()
            target.playbackState.value = target.playbackState.value.copy(muted = false)
            val focus = onMain { LuxAudioFocus(context, target, Looper.getMainLooper()) }
            try {
                onMain { target.play() }
                awaitPaused(target, false)
                block(target, focus)
            } finally {
                onMain { focus.close() }
            }
        }
    }

    private fun otherClient(gain: Int): AudioFocusRequest =
        AudioFocusRequest.Builder(gain).setOnAudioFocusChangeListener {}.build()

    @Test
    fun aCallLikeInterruptionPausesAndResumes() {
        withPlayingTarget { target, _ ->
            val call = otherClient(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT)
            assertEquals(AudioManager.AUDIOFOCUS_REQUEST_GRANTED, manager.requestAudioFocus(call))
            awaitPaused(target, true)

            manager.abandonAudioFocusRequest(call)

            awaitPaused(target, false)
        }
    }

    @Test
    fun anotherApplicationTakingFocusPauses() {
        withPlayingTarget { target, _ ->
            val other = otherClient(AudioManager.AUDIOFOCUS_GAIN)
            try {
                assertEquals(AudioManager.AUDIOFOCUS_REQUEST_GRANTED, manager.requestAudioFocus(other))

                awaitPaused(target, true)
            } finally {
                manager.abandonAudioFocusRequest(other)
            }
        }
    }

    @Test
    fun unpluggingHeadphonesPauses() {
        withPlayingTarget { target, focus ->
            onMain { focus.noisyReceiver.onReceive(context, Intent(AudioManager.ACTION_AUDIO_BECOMING_NOISY)) }

            awaitPaused(target, true)
        }
    }
}
