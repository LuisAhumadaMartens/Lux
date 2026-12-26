package cat.lux.session

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.Handler
import android.os.Looper
import cat.lux.core.LuxPlayer
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.android.asCoroutineDispatcher
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch

public class LuxAudioFocus internal constructor(
    context: Context,
    private val target: SessionTarget,
    looper: Looper,
) : AutoCloseable {
    public constructor(context: Context, player: LuxPlayer, looper: Looper = Looper.getMainLooper()) :
        this(context, PlayerSessionTarget(player), looper)

    private val application = context.applicationContext
    private val handler = Handler(looper)
    private val manager = application.getSystemService(AudioManager::class.java)
    private val scope = CoroutineScope(SupervisorJob() + handler.asCoroutineDispatcher().immediate)
    private var closed = false

    private val focusListener: AudioManager.OnAudioFocusChangeListener =
        AudioManager.OnAudioFocusChangeListener { change ->
            when (change) {
                AudioManager.AUDIOFOCUS_GAIN -> policy.onGain()
                AudioManager.AUDIOFOCUS_LOSS -> policy.onLoss()
                AudioManager.AUDIOFOCUS_LOSS_TRANSIENT -> policy.onTransientLoss()
                else -> Unit
            }
        }

    private val request: AudioFocusRequest =
        AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
                    .build(),
            )
            .setOnAudioFocusChangeListener(focusListener, handler)
            .build()

    private val policy: AudioFocusPolicy =
        AudioFocusPolicy(
            target,
            object : FocusRequester {
                override fun request(): Boolean =
                    manager.requestAudioFocus(request) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED

                override fun abandon() {
                    manager.abandonAudioFocusRequest(request)
                }
            },
        )

    internal val noisyReceiver: BroadcastReceiver =
        object : BroadcastReceiver() {
            override fun onReceive(context: Context, intent: Intent) {
                if (intent.action == AudioManager.ACTION_AUDIO_BECOMING_NOISY) {
                    policy.onBecomingNoisy()
                }
            }
        }

    init {
        application.registerReceiver(
            noisyReceiver,
            IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY),
            null,
            handler,
        )
        scope.launch { target.playbackState.collect { policy.onPlaybackState(it) } }
    }

    public fun refresh() {
        if (!closed) {
            policy.onPlaybackState(target.playbackState.value)
        }
    }

    override fun close() {
        if (closed) {
            return
        }
        closed = true
        scope.cancel()
        application.unregisterReceiver(noisyReceiver)
        policy.release()
    }
}
