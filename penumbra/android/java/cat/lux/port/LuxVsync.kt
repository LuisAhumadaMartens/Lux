package cat.lux.port

import android.os.Handler
import android.os.HandlerThread
import android.view.Choreographer

public class LuxVsync(private var listener: Long) : Choreographer.FrameCallback {
    private val thread = HandlerThread("lux-vsync").apply { start() }
    private val handler = Handler(thread.looper)
    private val lock = Any()

    public fun start() {
        handler.post { Choreographer.getInstance().postFrameCallback(this) }
    }

    public fun stop() {
        synchronized(lock) { listener = 0L }
        thread.quitSafely()
    }

    override fun doFrame(frameTimeNanos: Long) {
        synchronized(lock) {
            if (listener != 0L) {
                nativeOnVsync(listener, frameTimeNanos)
                Choreographer.getInstance().postFrameCallback(this)
            }
        }
    }

    private external fun nativeOnVsync(listener: Long, frameTimeNanos: Long)
}
