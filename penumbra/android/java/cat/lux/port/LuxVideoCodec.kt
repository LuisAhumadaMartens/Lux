package cat.lux.port

import android.media.MediaCodec
import android.media.MediaCodecInfo.CodecCapabilities
import android.media.MediaFormat
import android.os.Handler
import android.os.HandlerThread
import android.util.Log
import android.view.Surface
import java.nio.ByteBuffer
import kotlin.math.max

public class LuxVideoCodec private constructor(
    private val codec: MediaCodec,
    private val thread: HandlerThread,
    private var listener: Long,
    public val adaptive: Boolean,
    public val maxWidth: Int,
    public val maxHeight: Int,
) : MediaCodec.Callback() {
    private val handler = Handler(thread.looper)
    private val lock = Any()
    private val codecLock = Any()
    private var released = false
    private var epoch = 0L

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

    public fun releaseOutput(index: Int, renderTimeNs: Long): Int = guard {
        if (renderTimeNs < 0) {
            codec.releaseOutputBuffer(index, false)
        } else {
            codec.releaseOutputBuffer(index, renderTimeNs)
        }
    }

    public fun setSurface(surface: Surface): Int = guard { codec.setOutputSurface(surface) }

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
        val endOfStream = info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0
        report {
            nativeOnOutput(it, epoch, index, info.presentationTimeUs, info.size > 0, endOfStream)
        }
    }

    override fun onOutputFormatChanged(codec: MediaCodec, format: MediaFormat) {
        val width = visible(format, "crop-left", "crop-right", MediaFormat.KEY_WIDTH)
        val height = visible(format, "crop-top", "crop-bottom", MediaFormat.KEY_HEIGHT)
        report { nativeOnSize(it, width, height) }
    }

    override fun onError(codec: MediaCodec, error: MediaCodec.CodecException) {
        Log.w(TAG, "codec error " + error.diagnosticInfo, error)
        report { nativeOnError(it, error.isTransient) }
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
        index: Int,
        presentationUs: Long,
        hasPicture: Boolean,
        endOfStream: Boolean,
    )

    private external fun nativeOnSize(listener: Long, width: Int, height: Int)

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
        private const val TAG = "LuxVideoCodec"
        private const val OK = 0
        private const val TRANSIENT = 1
        private const val FATAL = 2
        private const val ADAPTIVE_LONG_EDGE = 1920
        private const val ADAPTIVE_SHORT_EDGE = 1080
        private const val SMALLEST_INPUT_BYTES = 1 shl 20

        @JvmStatic
        public fun create(
            name: String,
            mime: String,
            width: Int,
            height: Int,
            codecSpecificData: Array<ByteArray>,
            surface: Surface,
            listener: Long,
        ): LuxVideoCodec? =
            createWithRotation(name, mime, width, height, 0, codecSpecificData, surface, listener)

        @JvmStatic
        private fun createWithRotation(
            name: String,
            mime: String,
            width: Int,
            height: Int,
            rotationDegrees: Int,
            codecSpecificData: Array<ByteArray>,
            surface: Surface,
            listener: Long,
        ): LuxVideoCodec? {
            var codec: MediaCodec? = null
            var thread: HandlerThread? = null
            return try {
                val created = MediaCodec.createByCodecName(name)
                codec = created
                val capabilities = created.codecInfo.getCapabilitiesForType(mime)
                var maxWidth = width
                var maxHeight = height
                val adaptive =
                    capabilities.isFeatureSupported(CodecCapabilities.FEATURE_AdaptivePlayback)
                if (adaptive) {
                    val portrait = height > width
                    val boundWidth = max(width, if (portrait) ADAPTIVE_SHORT_EDGE else ADAPTIVE_LONG_EDGE)
                    val boundHeight = max(height, if (portrait) ADAPTIVE_LONG_EDGE else ADAPTIVE_SHORT_EDGE)
                    if (capabilities.videoCapabilities?.isSizeSupported(boundWidth, boundHeight) == true) {
                        maxWidth = boundWidth
                        maxHeight = boundHeight
                    }
                }
                val format = MediaFormat.createVideoFormat(mime, width, height)
                if (rotationDegrees != 0) {
                    format.setInteger(MediaFormat.KEY_ROTATION, rotationDegrees)
                }
                codecSpecificData.forEachIndexed { index, data ->
                    format.setByteBuffer("csd-$index", ByteBuffer.wrap(data))
                }
                if (adaptive) {
                    format.setInteger(MediaFormat.KEY_MAX_WIDTH, maxWidth)
                    format.setInteger(MediaFormat.KEY_MAX_HEIGHT, maxHeight)
                }
                format.setInteger(
                    MediaFormat.KEY_MAX_INPUT_SIZE,
                    max(SMALLEST_INPUT_BYTES, maxWidth * maxHeight * 3 / 4),
                )
                val callbacks = HandlerThread("lux-video-codec").apply { start() }
                thread = callbacks
                val wrapper =
                    LuxVideoCodec(created, callbacks, listener, adaptive, maxWidth, maxHeight)
                created.setCallback(wrapper, wrapper.handler)
                created.configure(format, surface, null, 0)
                wrapper
            } catch (error: Exception) {
                Log.w(TAG, "cannot create $name for $mime", error)
                codec?.release()
                thread?.quitSafely()
                null
            }
        }

        private fun visible(format: MediaFormat, low: String, high: String, whole: String): Int =
            if (format.containsKey(low) && format.containsKey(high)) {
                format.getInteger(high) - format.getInteger(low) + 1
            } else {
                format.getInteger(whole)
            }
    }
}
