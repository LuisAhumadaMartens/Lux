package cat.lux.core

import android.os.Handler
import android.os.Looper
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.android.asCoroutineDispatcher

internal interface LuxScheduler {
    val dispatcher: CoroutineDispatcher

    fun isCurrent(): Boolean

    fun post(task: Runnable)

    fun postDelayed(task: Runnable, delayMillis: Long)

    fun remove(task: Runnable)
}

internal class LooperScheduler(private val looper: Looper) : LuxScheduler {
    private val handler = Handler(looper)

    override val dispatcher: CoroutineDispatcher = handler.asCoroutineDispatcher().immediate

    override fun isCurrent(): Boolean = Looper.myLooper() === looper

    override fun post(task: Runnable) {
        handler.post(task)
    }

    override fun postDelayed(task: Runnable, delayMillis: Long) {
        handler.postDelayed(task, delayMillis)
    }

    override fun remove(task: Runnable) {
        handler.removeCallbacks(task)
    }
}
