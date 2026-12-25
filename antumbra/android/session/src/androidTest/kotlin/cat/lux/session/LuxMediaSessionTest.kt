package cat.lux.session

import android.content.ComponentName
import android.content.Context
import android.os.Looper
import android.view.KeyEvent
import androidx.media3.common.MediaMetadata
import androidx.media3.common.Player
import androidx.media3.session.MediaController
import androidx.media3.session.SessionToken
import androidx.test.core.app.ActivityScenario
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.core.LuxPlayer
import cat.lux.settings.LuxSettings
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxMediaSessionTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()

    private fun connect(token: SessionToken): MediaController =
        MediaController.Builder(context, token)
            .setApplicationLooper(Looper.getMainLooper())
            .buildAsync()
            .get(TIMEOUT_SECONDS, TimeUnit.SECONDS)

    private fun awaitPaused(player: LuxPlayer, paused: Boolean) {
        runBlocking {
            withTimeout(TimeUnit.SECONDS.toMillis(TIMEOUT_SECONDS)) {
                player.playbackState.first { it.paused == paused }
            }
        }
    }

    @Test
    fun aMediaControllerPlaysAndPausesTheNativePlayer() {
        ActivityScenario.launch(TestActivity::class.java).use {
            val player = onMain { LuxPlayer() }
            val media = onMain { LuxMediaSession(context, player, id = "native") }
            try {
                val controller = connect(media.session.token)
                onMain { controller.play() }
                awaitPaused(player, false)
                onMain { controller.pause() }
                awaitPaused(player, true)
                onMain { controller.release() }
            } finally {
                onMain {
                    media.close()
                    player.close()
                }
            }
        }
    }

    @Test
    fun systemControlsPlayPauseAndSeek() {
        ActivityScenario.launch(TestActivity::class.java).use {
            val target = RecordingTarget()
            val media = onMain { LuxMediaSession(context, target, Looper.getMainLooper(), null, "system") }
            try {
                val system = android.media.session.MediaController(context, media.session.platformToken)

                system.transportControls.play()
                target.calls.awaitValue("play")
                system.transportControls.pause()
                target.calls.awaitValue("pause")
                system.transportControls.seekTo(42_000)
                target.calls.awaitValue("seek:42.0")
                assertTrue(
                    system.dispatchMediaButtonEvent(KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MEDIA_PLAY)),
                )
                target.calls.awaitValue("play")
                system.dispatchMediaButtonEvent(KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MEDIA_PAUSE))
                target.calls.awaitValue("pause")
            } finally {
                onMain { media.close() }
            }
        }
    }

    @Test
    fun controllersSeeTheItemAndItsSeekingRules() {
        val target = RecordingTarget()
        val media = onMain { LuxMediaSession(context, target, Looper.getMainLooper(), null, "state") }
        try {
            onMain {
                media.metadata = MediaMetadata.Builder().setTitle("Film").build()
                assertEquals(120_000L, media.player.duration)
                assertEquals("Film", media.player.mediaMetadata.title)
                assertTrue(media.player.isCommandAvailable(Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM))
                media.adBreakActive = true
                assertFalse(media.player.isCommandAvailable(Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM))
                assertTrue(media.player.isCommandAvailable(Player.COMMAND_PLAY_PAUSE))
                target.settings[LuxSettings.UI_NOW_PLAYING_ENABLED.name] = false
                media.refresh()
                assertFalse(media.player.isCommandAvailable(Player.COMMAND_PLAY_PAUSE))
                assertEquals(0, media.player.mediaItemCount)
            }
        } finally {
            onMain { media.close() }
        }
    }

    @Test
    fun aControllerMutesAndUnmutesWithoutLosingTheVolume() {
        val target = RecordingTarget()
        val media = onMain { LuxMediaSession(context, target, Looper.getMainLooper(), null, "mute") }
        try {
            onMain { media.player.unmute() }
            target.calls.awaitValue("muted:false")
            onMain { media.player.mute() }
            target.calls.awaitValue("muted:true")
            assertEquals(1.0, target.playbackState.value.volume, 0.0)
        } finally {
            onMain { media.close() }
        }
    }

    @Test
    fun removingTheTaskStopsAServiceWithoutBackgroundPlayback() {
        ActivityScenario.launch(TestActivity::class.java).use {
            val token = SessionToken(context, ComponentName(context, TestPlaybackService::class.java))
            val controller = connect(token)
            try {
                val service = TestPlaybackService.services.next()
                onMain { controller.play() }
                service.target.calls.awaitValue("play")

                onMain {
                    service.target.settings[LuxSettings.UI_NOW_PLAYING_ENABLED.name] = false
                    service.mediaSession?.refresh()
                    service.onTaskRemoved(null)
                }

                service.target.calls.awaitValue("pause")
            } finally {
                onMain { controller.release() }
            }
        }
    }
}
