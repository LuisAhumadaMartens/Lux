package cat.lux.session

import android.os.Looper
import java.util.concurrent.LinkedBlockingQueue

class TestPlaybackService : LuxPlaybackService() {
    internal val target = RecordingTarget()

    override fun onCreateMediaSession(): LuxMediaSession {
        services.add(this)
        return LuxMediaSession(this, target, Looper.getMainLooper(), null, "service")
    }

    override fun onDestroy() {
        super.onDestroy()
        destroyed.add(this)
    }

    internal companion object {
        val services = LinkedBlockingQueue<TestPlaybackService>()
        val destroyed = LinkedBlockingQueue<TestPlaybackService>()
    }
}
