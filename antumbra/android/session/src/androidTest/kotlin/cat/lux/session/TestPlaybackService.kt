package cat.lux.session

import android.os.Looper
import java.util.concurrent.LinkedBlockingQueue

class TestPlaybackService : LuxPlaybackService() {
    internal val target = RecordingTarget()

    override fun onCreateMediaSession(): LuxMediaSession {
        running = this
        return LuxMediaSession(this, target, Looper.getMainLooper(), null, "service")
    }

    override fun onDestroy() {
        super.onDestroy()
        if (running === this) running = null
        destroyed.add(this)
    }

    internal companion object {
        var running: TestPlaybackService? = null
        val destroyed = LinkedBlockingQueue<TestPlaybackService>()
    }
}
