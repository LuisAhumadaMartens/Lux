package cat.lux.penumbra.net

import android.content.Context
import android.net.http.HttpEngine
import android.os.Build
import android.os.ext.SdkExtensions
import android.security.NetworkSecurityPolicy
import okhttp3.OkHttpClient
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.atomic.AtomicInteger

internal class HttpRequestData(
    val id: Long,
    val url: String,
    val method: String,
    val headers: List<Pair<String, String>>,
    val body: ByteArray?,
    val connectTimeoutMillis: Int,
    val priority: Int,
    val paused: Boolean,
)

internal class HttpBridge(context: Context, stack: Int) {
    private val executor: ExecutorService = Executors.newCachedThreadPool { task ->
        Thread(task, "lux-http-${threads.incrementAndGet()}").apply { isDaemon = true }
    }
    private val engine: HttpEngine? = createEngine(context.applicationContext, stack)
    private val client: OkHttpClient? = if (engine == null) newOkHttpClient() else null
    private val lock = Any()
    private val active = HashSet<HttpExchange>()
    private var closed = false
    private val monitor = NetworkMonitor(context.applicationContext, ::networkChanged).apply { start() }

    fun cleartextPermitted(host: ByteArray): Boolean =
        NetworkSecurityPolicy.getInstance().isCleartextTrafficPermitted(String(host, Charsets.UTF_8))

    fun open(
        id: Long,
        url: ByteArray,
        method: ByteArray,
        headers: Array<ByteArray>,
        body: ByteArray?,
        connectTimeoutMillis: Int,
        priority: Int,
        paused: Boolean,
    ): HttpExchange {
        val request = HttpRequestData(
            id,
            String(url, Charsets.UTF_8),
            String(method, Charsets.UTF_8),
            (0 until headers.size / 2).map {
                String(headers[it * 2], Charsets.UTF_8) to String(headers[it * 2 + 1], Charsets.UTF_8)
            },
            body,
            connectTimeoutMillis,
            priority,
            paused,
        )
        val exchange = engine?.let { EngineExchange(it, request, executor, ::release) }
            ?: OkHttpExchange(checkNotNull(client), request, executor, ::release)
        synchronized(lock) {
            check(!closed) { "the stack is closed" }
            active.add(exchange)
        }
        var started = false
        try {
            exchange.start()
            started = true
            return exchange
        } finally {
            if (!started) {
                release(exchange)
            }
        }
    }

    fun close() {
        val idle = synchronized(lock) {
            closed = true
            active.isEmpty()
        }
        monitor.stop()
        if (idle) {
            shutDown()
        }
    }

    private fun networkChanged() {
        val stranded = synchronized(lock) { active.toList() }
        stranded.forEach { it.networkChanged() }
        client?.connectionPool?.evictAll()
    }

    private fun release(exchange: HttpExchange) {
        val idle = synchronized(lock) {
            active.remove(exchange) && closed && active.isEmpty()
        }
        if (idle) {
            shutDown()
        }
    }

    private fun shutDown() {
        try {
            executor.execute {
                try {
                    engine?.shutdown()
                } catch (_: IllegalStateException) {
                }
                client?.connectionPool?.evictAll()
                executor.shutdown()
            }
        } catch (_: RejectedExecutionException) {
        }
    }

    private fun createEngine(context: Context, stack: Int): HttpEngine? {
        if (stack == STACK_OKHTTP) {
            return null
        }
        val available = Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE ||
            (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S &&
                SdkExtensions.getExtensionVersion(Build.VERSION_CODES.S) >= ENGINE_EXTENSION)
        if (!available) {
            check(stack == STACK_AUTO) { "HttpEngine is not available on this device" }
            return null
        }
        return HttpEngine.Builder(context).build()
    }

    private companion object {
        const val STACK_AUTO = 0
        const val STACK_OKHTTP = 2
        const val ENGINE_EXTENSION = 7
        val threads = AtomicInteger()
    }
}
