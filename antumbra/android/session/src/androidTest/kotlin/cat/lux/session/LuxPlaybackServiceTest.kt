package cat.lux.session

import android.app.Notification
import android.app.NotificationManager
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.media.session.MediaSession
import androidx.media3.common.MediaMetadata
import androidx.media3.session.MediaController
import androidx.media3.session.SessionToken
import androidx.test.core.app.ActivityScenario
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import cat.lux.settings.LuxSettings
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class LuxPlaybackServiceTest {
    private val context = ApplicationProvider.getApplicationContext<Context>()
    private val notifications = context.getSystemService(NotificationManager::class.java)

    @Before
    fun clear() {
        notifications.cancelAll()
        TestPlaybackService.services.clear()
        TestPlaybackService.destroyed.clear()
    }

    private fun withService(block: (TestPlaybackService, MediaController) -> Unit) {
        ActivityScenario.launch(TestActivity::class.java).use {
            val component = ComponentName(context, TestPlaybackService::class.java)
            val controller = connect(context, SessionToken(context, component))
            try {
                block(TestPlaybackService.services.next(), controller)
            } finally {
                onMain { controller.release() }
                context.stopService(Intent().setComponent(component))
                TestPlaybackService.destroyed.next()
                notifications.cancelAll()
            }
        }
    }

    private fun notification(action: String): Notification =
        eventually("media notification offering $action") {
            notifications.activeNotifications
                .map { it.notification }
                .firstOrNull { posted ->
                    posted.extras.getCharSequence(Notification.EXTRA_TITLE)?.toString() == TITLE &&
                        posted.actions.orEmpty().any { it.title.toString() == action }
                }
        }

    private fun Notification.press(action: String) {
        actions.single { it.title.toString() == action }.actionIntent.send()
    }

    @Suppress("DEPRECATION")
    private fun Notification.systemController(): android.media.session.MediaController {
        val token = checkNotNull(extras.getParcelable<MediaSession.Token>(Notification.EXTRA_MEDIA_SESSION))
        return android.media.session.MediaController(context, token)
    }

    @Test
    fun theNotificationPlaysPausesAndSeeks() {
        withService { service, controller ->
            onMain {
                checkNotNull(service.mediaSession).metadata = MediaMetadata.Builder().setTitle(TITLE).build()
                controller.play()
            }
            service.target.calls.awaitValue("play")

            notification("Pause").press("Pause")
            service.target.calls.awaitValue("pause")

            val paused = notification("Play")
            paused.systemController().transportControls.seekTo(42_000)
            service.target.calls.awaitValue("seek:42.0")
            paused.press("Play")
            service.target.calls.awaitValue("play")
            notification("Pause")
        }
    }

    @Test
    fun removingTheTaskStopsAServiceWithoutBackgroundPlayback() {
        withService { service, controller ->
            onMain { controller.play() }
            service.target.calls.awaitValue("play")

            onMain {
                service.target.settings[LuxSettings.UI_NOW_PLAYING_ENABLED.name] = false
                service.mediaSession?.refresh()
                service.onTaskRemoved(null)
            }

            service.target.calls.awaitValue("pause")
        }
    }

    @Test
    fun backgroundPlaybackKeepsTheServicePlaying() {
        withService { service, controller ->
            onMain {
                service.target.settings[LuxSettings.PLAYBACK_BACKGROUND_ENABLED.name] = true
                controller.play()
            }
            service.target.calls.awaitValue("play")
            eventually("foreground service") { onMain { service.isPlaybackOngoing }.takeIf { it } }

            leaveTheApplication()
            onMain {
                service.onTaskRemoved(null)
                controller.seekTo(5_000)
            }

            assertEquals("seek:5.0", service.target.calls.next())
            assertFalse(service.target.playbackState.value.paused)
        }
    }

    private companion object {
        private const val TITLE = "Lux service test"
    }
}
