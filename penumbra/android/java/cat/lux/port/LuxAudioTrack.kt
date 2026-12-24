package cat.lux.port

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioRouting
import android.media.AudioTimestamp
import android.media.AudioTrack
import android.os.Handler
import android.os.Looper
import android.util.Log
import java.nio.ByteBuffer
import kotlin.math.max

public class LuxAudioTrack private constructor(private val track: AudioTrack) :
    AudioRouting.OnRoutingChangedListener {
    public val bufferFrames: Int
        get() = track.bufferSizeInFrames

    private val stamp = AudioTimestamp()
    private var device: Int? = null

    @Volatile
    private var routeChanged = false

    public fun play(): Boolean = try {
        track.play()
        true
    } catch (error: IllegalStateException) {
        Log.w(TAG, "play failed", error)
        false
    }

    public fun write(data: ByteBuffer): Int =
        track.write(data, data.remaining(), AudioTrack.WRITE_NON_BLOCKING)

    public fun head(): Int = track.playbackHeadPosition

    public fun timestamp(out: LongArray): Boolean {
        if (!track.getTimestamp(stamp)) {
            return false
        }
        out[0] = stamp.framePosition
        out[1] = stamp.nanoTime
        return true
    }

    public fun underruns(): Int = track.underrunCount

    public fun takeRouteChange(): Boolean {
        val changed = routeChanged
        if (changed) {
            routeChanged = false
        }
        return changed
    }

    public fun release() {
        track.removeOnRoutingChangedListener(this)
        try {
            track.pause()
            track.flush()
        } catch (error: IllegalStateException) {
            Log.w(TAG, "stop failed", error)
        }
        track.release()
    }

    override fun onRoutingChanged(router: AudioRouting) {
        val current = router.routedDevice?.id ?: return
        val previous = device
        device = current
        if (previous != null && previous != current) {
            routeChanged = true
        }
    }

    public companion object {
        private const val TAG = "LuxAudioTrack"
        private const val BUFFERS_PER_SECOND = 10

        @JvmStatic
        public fun create(sampleRate: Int, channelCount: Int): LuxAudioTrack? = try {
            val format = AudioFormat.Builder()
                .setEncoding(AudioFormat.ENCODING_PCM_FLOAT)
                .setSampleRate(sampleRate)
            val mask = positionalMask(channelCount)
            if (mask != null) {
                format.setChannelMask(mask)
            } else {
                format.setChannelIndexMask((1 shl channelCount) - 1)
            }
            val minimum = AudioTrack.getMinBufferSize(
                sampleRate,
                mask ?: AudioFormat.CHANNEL_OUT_STEREO,
                AudioFormat.ENCODING_PCM_FLOAT,
            )
            val tenth = sampleRate / BUFFERS_PER_SECOND * channelCount * Float.SIZE_BYTES
            val track = AudioTrack.Builder()
                .setAudioAttributes(
                    AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
                        .build(),
                )
                .setAudioFormat(format.build())
                .setTransferMode(AudioTrack.MODE_STREAM)
                .setBufferSizeInBytes(max(minimum * 2, tenth))
                .build()
            if (track.state == AudioTrack.STATE_INITIALIZED) {
                LuxAudioTrack(track).also {
                    track.addOnRoutingChangedListener(it, Handler(Looper.getMainLooper()))
                }
            } else {
                track.release()
                null
            }
        } catch (error: Exception) {
            Log.w(TAG, "cannot open $channelCount channels at $sampleRate Hz", error)
            null
        }

        private fun positionalMask(channelCount: Int): Int? = when (channelCount) {
            1 -> AudioFormat.CHANNEL_OUT_MONO
            2 -> AudioFormat.CHANNEL_OUT_STEREO
            4 -> AudioFormat.CHANNEL_OUT_QUAD
            6 -> AudioFormat.CHANNEL_OUT_5POINT1
            8 -> AudioFormat.CHANNEL_OUT_7POINT1_SURROUND
            else -> null
        }
    }
}
