package cat.lux.session

import android.app.PendingIntent
import android.content.Context
import android.os.Looper
import androidx.media3.common.MediaMetadata
import androidx.media3.session.MediaSession
import cat.lux.core.LuxPlayer
import cat.lux.settings.LuxSettings

public class LuxMediaSession internal constructor(
    context: Context,
    private val target: SessionTarget,
    looper: Looper,
    sessionActivity: PendingIntent?,
    id: String,
) : AutoCloseable {
    public constructor(
        context: Context,
        player: LuxPlayer,
        looper: Looper = Looper.getMainLooper(),
        sessionActivity: PendingIntent? = null,
        id: String = "",
    ) : this(context, PlayerSessionTarget(player), looper, sessionActivity, id)

    public val player: LuxSessionPlayer = LuxSessionPlayer(target, looper)

    public val audioFocus: LuxAudioFocus = LuxAudioFocus(context, target, looper)

    public val session: MediaSession =
        try {
            MediaSession.Builder(context, player)
                .setId(id)
                .also { builder -> sessionActivity?.let { builder.setSessionActivity(it) } }
                .build()
        } catch (failure: Throwable) {
            player.release()
            audioFocus.close()
            throw failure
        }

    private var closed = false

    public var metadata: MediaMetadata
        get() = player.metadata
        set(value) {
            player.metadata = value
        }

    public var adBreakActive: Boolean
        get() = player.adBreakActive
        set(value) {
            player.adBreakActive = value
        }

    public val backgroundPlaybackEnabled: Boolean
        get() = !target.isClosed && target.setting(LuxSettings.PLAYBACK_BACKGROUND_ENABLED)

    public fun refresh() {
        player.refresh()
        audioFocus.refresh()
    }

    internal fun pauseHost() {
        if (!target.isClosed) {
            target.pause()
        }
    }

    override fun close() {
        if (closed) {
            return
        }
        closed = true
        session.release()
        player.release()
        audioFocus.close()
    }
}
