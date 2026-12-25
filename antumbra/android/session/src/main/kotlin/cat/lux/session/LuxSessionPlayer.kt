package cat.lux.session

import android.os.Handler
import android.os.Looper
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.PlaybackException
import androidx.media3.common.PlaybackParameters
import androidx.media3.common.Player
import androidx.media3.common.SimpleBasePlayer
import androidx.media3.common.util.UnstableApi
import cat.lux.core.LuxException
import cat.lux.core.LuxPlayer
import cat.lux.settings.LuxSettings
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.android.asCoroutineDispatcher
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.launch

@androidx.annotation.OptIn(markerClass = [UnstableApi::class])
public class LuxSessionPlayer internal constructor(
    private val target: SessionTarget,
    looper: Looper,
) : SimpleBasePlayer(looper) {
    public constructor(player: LuxPlayer, looper: Looper = Looper.getMainLooper()) :
        this(PlayerSessionTarget(player), looper)

    private val scope = CoroutineScope(SupervisorJob() + Handler(looper).asCoroutineDispatcher().immediate)

    public var metadata: MediaMetadata = MediaMetadata.EMPTY
        set(value) {
            field = value
            refresh()
        }

    public var adBreakActive: Boolean = false
        set(value) {
            field = value
            refresh()
        }

    init {
        scope.launch {
            combine(target.playbackState, target.timeline) { playback, timeline -> playback to timeline }
                .collect { invalidateState() }
        }
    }

    public fun refresh(): Unit = invalidateState()

    override fun getState(): State {
        if (target.isClosed || !target.setting(LuxSettings.UI_NOW_PLAYING_ENABLED)) {
            return State.Builder()
                .setAvailableCommands(Player.Commands.Builder().add(Player.COMMAND_RELEASE).build())
                .build()
        }
        val playback = target.playbackState.value
        val snapshot = sessionSnapshot(playback, target.timeline.value)
        val commands = Player.Commands.Builder().addAll(*ALWAYS_AVAILABLE)
        if (snapshot.seekable && !adBreakActive) {
            commands.addAll(*SEEKING)
        }
        val step = target.setting(LuxSettings.UI_CONTROLS_SEEK_STEP_MS)
        val rate = playback.playbackRate.toFloat()
        val builder =
            State.Builder()
                .setAvailableCommands(commands.build())
                .setPlayWhenReady(!playback.paused, Player.PLAY_WHEN_READY_CHANGE_REASON_USER_REQUEST)
                .setPlaybackState(snapshot.state)
                .setVolume(if (playback.muted) 0f else playback.volume.toFloat().coerceIn(0f, 1f))
                .setPlaybackParameters(PlaybackParameters(if (rate > 0f) rate else 1f))
                .setSeekBackIncrementMs(step)
                .setSeekForwardIncrementMs(step)
        val error = playback.error
        if (error != null) {
            val message = error.detail?.let { "LUX-${it.code}" }
            builder.setPlayerError(PlaybackException(message, null, playbackErrorCode(error.code)))
        }
        if (snapshot.hasItem) {
            builder
                .setPlaylist(listOf(item(playback.source, snapshot)))
                .setContentPositionMs(snapshot.positionMs)
                .setContentBufferedPositionMs(PositionSupplier.getConstant(snapshot.bufferedMs))
        }
        return builder.build()
    }

    override fun handleSetPlayWhenReady(playWhenReady: Boolean): ListenableFuture<*> =
        act { if (playWhenReady) target.play() else target.pause() }

    override fun handlePrepare(): ListenableFuture<*> =
        act {
            if (target.playbackState.value.error != null) {
                target.load()
            }
        }

    override fun handleStop(): ListenableFuture<*> = act { target.pause() }

    override fun handleRelease(): ListenableFuture<*> {
        scope.cancel()
        return Futures.immediateVoidFuture()
    }

    override fun handleSetVolume(volume: Float, volumeOperationType: Int): ListenableFuture<*> =
        act {
            val requested = volume.coerceIn(0f, 1f).toDouble()
            when (volumeOperationType) {
                C.VOLUME_OPERATION_TYPE_MUTE -> target.setMuted(true)
                C.VOLUME_OPERATION_TYPE_UNMUTE -> {
                    target.setMuted(false)
                    if (target.playbackState.value.volume <= 0.0) {
                        target.setVolume(requested)
                    }
                }
                else -> {
                    target.setVolume(requested)
                    if (requested > 0.0 && target.playbackState.value.muted) {
                        target.setMuted(false)
                    }
                }
            }
        }

    override fun handleSetPlaybackParameters(playbackParameters: PlaybackParameters): ListenableFuture<*> =
        act { target.setPlaybackRate(playbackParameters.speed.toDouble()) }

    override fun handleSeek(mediaItemIndex: Int, positionMs: Long, seekCommand: Int): ListenableFuture<*> =
        act {
            val snapshot = sessionSnapshot(target.playbackState.value, target.timeline.value)
            if (seekCommand == Player.COMMAND_SEEK_TO_DEFAULT_POSITION && snapshot.live) {
                target.seekToLive()
            } else if (positionMs >= 0) {
                target.seekTo(snapshot.windowStartSeconds + positionMs / MILLIS_PER_SECOND)
            } else {
                target.seekTo(snapshot.windowStartSeconds)
            }
        }

    private fun item(source: String, snapshot: SessionSnapshot): MediaItemData {
        val mediaItem = MediaItem.Builder().setMediaMetadata(metadata).build()
        return MediaItemData.Builder(source)
            .setMediaItem(mediaItem)
            .setMediaMetadata(metadata)
            .setDurationUs(if (snapshot.durationMs < 0) snapshot.durationMs else snapshot.durationMs * MICROS_PER_MILLI)
            .setIsSeekable(snapshot.seekable && !adBreakActive)
            .setIsDynamic(snapshot.live)
            .setLiveConfiguration(if (snapshot.live) MediaItem.LiveConfiguration.UNSET else null)
            .build()
    }

    private inline fun act(action: () -> Unit): ListenableFuture<*> {
        if (!target.isClosed) {
            try {
                action()
            } catch (rejected: LuxException) {
                return Futures.immediateFailedFuture<Unit>(rejected)
            }
        }
        return Futures.immediateVoidFuture()
    }

    private companion object {
        private const val MILLIS_PER_SECOND = 1000.0
        private const val MICROS_PER_MILLI = 1000L

        private val ALWAYS_AVAILABLE =
            intArrayOf(
                Player.COMMAND_PLAY_PAUSE,
                Player.COMMAND_PREPARE,
                Player.COMMAND_STOP,
                Player.COMMAND_RELEASE,
                Player.COMMAND_GET_CURRENT_MEDIA_ITEM,
                Player.COMMAND_GET_TIMELINE,
                Player.COMMAND_GET_METADATA,
                Player.COMMAND_GET_VOLUME,
                Player.COMMAND_SET_VOLUME,
                Player.COMMAND_SET_SPEED_AND_PITCH,
            )

        private val SEEKING =
            intArrayOf(
                Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM,
                Player.COMMAND_SEEK_BACK,
                Player.COMMAND_SEEK_FORWARD,
                Player.COMMAND_SEEK_TO_DEFAULT_POSITION,
            )
    }
}
