package cat.lux.session

import android.content.Intent
import androidx.media3.session.MediaSession
import androidx.media3.session.MediaSessionService

public abstract class LuxPlaybackService : MediaSessionService() {
    public var mediaSession: LuxMediaSession? = null
        private set

    protected abstract fun onCreateMediaSession(): LuxMediaSession

    override fun onCreate() {
        super.onCreate()
        val created = onCreateMediaSession()
        mediaSession = created
        addSession(created.session)
    }

    override fun onGetSession(controllerInfo: MediaSession.ControllerInfo): MediaSession? = mediaSession?.session

    override fun onTaskRemoved(rootIntent: Intent?) {
        if (mediaSession?.backgroundPlaybackEnabled == true) {
            super.onTaskRemoved(rootIntent)
        } else {
            mediaSession?.pauseHost()
            pauseAllPlayersAndStopSelf()
        }
    }

    override fun onDestroy() {
        mediaSession?.close()
        mediaSession = null
        super.onDestroy()
    }
}
