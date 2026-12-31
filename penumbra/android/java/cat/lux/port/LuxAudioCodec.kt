package cat.lux.port

import android.media.AudioFormat
import android.media.MediaCodec
import android.media.MediaFormat
import android.os.Handler
import android.os.HandlerThread
import android.util.Log
import java.nio.ByteBuffer

public class LuxAudioCodec private constructor(
    private val codec: MediaCodec,
    private val thread: HandlerThread,
    private var listener: Long,
) : MediaCodec.Callback() {
    private val handler = Handler(thread.looper)
    private val lock = Any()
    private val codecLock = Any()
    private var released = false
    private var epoch = 0L

    @Volatile
    private var requestedEpoch = 0L

    public fun start(): Int = guard { codec.start() }

    public fun queueInput(index: Int, data: ByteBuffer?, presentationUs: Long, endOfStream: Boolean): Int {
        var fits = true
        val status = guard {
            val buffer = checkNotNull(codec.getInputBuffer(index))
            buffer.clear()
            if (data != null) {
                fits = data.remaining() <= buffer.capacity()
                if (fits) {
                    buffer.put(data)
                }
            }
            if (fits) {
                val flags = if (endOfStream) MediaCodec.BUFFER_FLAG_END_OF_STREAM else 0
                codec.queueInputBuffer(index, 0, buffer.position(), presentationUs, flags)
            }
        }
        return if (fits) status else FATAL
    }

    public fun flush(next: Long): Int = guard {
        requestedEpoch = next
        codec.flush()
        handler.post { resume(next) }
    }

    public fun release() {
        synchronized(lock) { listener = 0L }
        synchronized(codecLock) {
            released = true
            try {
                codec.release()
            } catch (error: IllegalStateException) {
                Log.w(TAG, "release failed", error)
            }
        }
        thread.quitSafely()
    }

    override fun onInputBufferAvailable(codec: MediaCodec, index: Int) {
        report { nativeOnInput(it, epoch, index) }
    }

    override fun onOutputBufferAvailable(codec: MediaCodec, index: Int, info: MediaCodec.BufferInfo) {
        var format: MediaFormat? = null
        var data: ByteArray? = null
        val status = guard {
            if (epoch == requestedEpoch) {
                val current = codec.getOutputFormat(index)
                if (info.size > 0) {
                    val encoding = current.encoding()
                    check(
                        encoding == AudioFormat.ENCODING_PCM_16BIT ||
                            encoding == AudioFormat.ENCODING_PCM_FLOAT,
                    ) { "unsupported PCM encoding $encoding" }
                    val buffer = checkNotNull(codec.getOutputBuffer(index))
                    buffer.limit(info.offset + info.size)
                    buffer.position(info.offset)
                    data = ByteArray(info.size).also { buffer.get(it) }
                }
                codec.releaseOutputBuffer(index, false)
                format = current
            }
        }
        format?.let { deliver(it, info, data) }
        if (status == FATAL && epoch == requestedEpoch) {
            report { nativeOnError(it, false) }
        }
    }

    override fun onOutputFormatChanged(codec: MediaCodec, format: MediaFormat): Unit = Unit

    override fun onError(codec: MediaCodec, error: MediaCodec.CodecException) {
        Log.w(TAG, "codec error " + error.diagnosticInfo, error)
        report { nativeOnError(it, error.isTransient) }
    }

    private fun deliver(format: MediaFormat, info: MediaCodec.BufferInfo, data: ByteArray?) {
        val endOfStream = info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0
        report {
            nativeOnOutput(
                it,
                epoch,
                info.presentationTimeUs,
                format.getInteger(MediaFormat.KEY_SAMPLE_RATE),
                format.getInteger(MediaFormat.KEY_CHANNEL_COUNT),
                format.optional(MediaFormat.KEY_CHANNEL_MASK, 0),
                format.encoding() == AudioFormat.ENCODING_PCM_FLOAT,
                data,
                endOfStream,
            )
        }
    }

    private fun resume(next: Long) {
        val status = synchronized(codecLock) {
            if (released || next != requestedEpoch) {
                return
            }
            epoch = next
            guard { codec.start() }
        }
        if (status == FATAL) {
            report { nativeOnError(it, false) }
        }
    }

    private external fun nativeOnInput(listener: Long, epoch: Long, index: Int)

    private external fun nativeOnOutput(
        listener: Long,
        epoch: Long,
        presentationUs: Long,
        sampleRate: Int,
        channelCount: Int,
        channelMask: Int,
        floatSamples: Boolean,
        data: ByteArray?,
        endOfStream: Boolean,
    )

    private external fun nativeOnError(listener: Long, transient: Boolean)

    private inline fun report(deliver: (Long) -> Unit) {
        synchronized(lock) {
            if (listener != 0L) {
                deliver(listener)
            }
        }
    }

    private inline fun guard(call: () -> Unit): Int = synchronized(codecLock) {
        if (released) {
            return@synchronized FATAL
        }
        try {
            call()
            OK
        } catch (error: MediaCodec.CodecException) {
            Log.w(TAG, "codec call failed " + error.diagnosticInfo, error)
            if (error.isTransient) TRANSIENT else FATAL
        } catch (error: IllegalStateException) {
            Log.w(TAG, "codec call in the wrong state", error)
            FATAL
        } catch (error: IllegalArgumentException) {
            Log.w(TAG, "codec call rejected", error)
            FATAL
        }
    }

    public companion object {
        private const val TAG = "LuxAudioCodec"
        private const val OK = 0
        private const val TRANSIENT = 1
        private const val FATAL = 2

        @JvmStatic
        public fun create(
            name: String,
            mime: String,
            sampleRate: Int,
            channelCount: Int,
            adts: Boolean,
            codecSpecificData: Array<ByteArray>,
            listener: Long,
        ): LuxAudioCodec? {
            var codec: MediaCodec? = null
            var thread: HandlerThread? = null
            return try {
                val created = if (name.isEmpty()) {
                    MediaCodec.createDecoderByType(mime)
                } else {
                    MediaCodec.createByCodecName(name)
                }
                codec = created
                val format = MediaFormat.createAudioFormat(mime, sampleRate, channelCount)
                codecSpecificData.forEachIndexed { index, data ->
                    format.setByteBuffer("csd-$index", ByteBuffer.wrap(data))
                }
                if (adts) {
                    format.setInteger(MediaFormat.KEY_IS_ADTS, 1)
                }
                format.setInteger(MediaFormat.KEY_PCM_ENCODING, AudioFormat.ENCODING_PCM_FLOAT)
                val callbacks = HandlerThread("lux-audio-codec").apply { start() }
                thread = callbacks
                val wrapper = LuxAudioCodec(created, callbacks, listener)
                created.setCallback(wrapper, wrapper.handler)
                created.configure(format, null, null, 0)
                wrapper
            } catch (error: Exception) {
                Log.w(TAG, "cannot create a decoder for $mime", error)
                codec?.release()
                thread?.quitSafely()
                null
            }
        }

        private fun MediaFormat.optional(key: String, fallback: Int): Int =
            if (containsKey(key)) getInteger(key) else fallback

        private fun MediaFormat.encoding(): Int =
            optional(MediaFormat.KEY_PCM_ENCODING, AudioFormat.ENCODING_PCM_16BIT)
    }
}
