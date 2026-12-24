package cat.lux.session

import android.content.Context
import android.content.Intent
import android.media.AudioFocusRequest
import android.media.AudioManager
import androidx.test.core.app.ActivityScenario
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.core.LuxPlayer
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

    private fun awaitPaused(player: LuxPlayer, paused: Boolean) {
        runBlocking {
            withTimeout(TimeUnit.SECONDS.toMillis(TIMEOUT_SECONDS)) {
                player.playbackState.first { it.paused == paused }
            }
        }
    }

    private fun withPlayingPlayer(block: (LuxPlayer, LuxAudioFocus) -> Unit) {
        ActivityScenario.launch(TestActivity::class.java).use {
            val player = onMain { LuxPlayer() }
            val focus = onMain { LuxAudioFocus(context, player) }
            try {
                onMain { player.play() }
                awaitPaused(player, false)
                block(player, focus)
            } finally {
                onMain {
                    focus.close()
                    player.close()
                }
            }
        }
    }

    private fun otherClient(gain: Int): AudioFocusRequest =
        AudioFocusRequest.Builder(gain).setOnAudioFocusChangeListener {}.build()

    @Test
    fun aCallLikeInterruptionPausesAndResumes() {
        withPlayingPlayer { player, _ ->
            val call = otherClient(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT)
            assertEquals(AudioManager.AUDIOFOCUS_REQUEST_GRANTED, manager.requestAudioFocus(call))
            awaitPaused(player, true)

            manager.abandonAudioFocusRequest(call)

            awaitPaused(player, false)
        }
    }

    @Test
    fun anotherApplicationTakingFocusPauses() {
        withPlayingPlayer { player, _ ->
            val other = otherClient(AudioManager.AUDIOFOCUS_GAIN)
            try {
                assertEquals(AudioManager.AUDIOFOCUS_REQUEST_GRANTED, manager.requestAudioFocus(other))

                awaitPaused(player, true)
            } finally {
                manager.abandonAudioFocusRequest(other)
            }
        }
    }

    @Test
    fun unpluggingHeadphonesPauses() {
        withPlayingPlayer { player, focus ->
            onMain { focus.noisyReceiver.onReceive(context, Intent(AudioManager.ACTION_AUDIO_BECOMING_NOISY)) }

            awaitPaused(player, true)
        }
    }
}
