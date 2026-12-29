package cat.lux.penumbra.net

import okhttp3.Authenticator
import okhttp3.Call
import okhttp3.CookieJar
import okhttp3.Headers
import okhttp3.Interceptor
import okhttp3.OkHttpClient
import okhttp3.Protocol
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import okhttp3.Response
import java.io.IOException
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URL
import java.util.concurrent.Executor
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.TimeUnit
import java.util.concurrent.locks.ReentrantLock
import javax.net.ssl.SSLException
import kotlin.concurrent.withLock

private class HeldStatus(var code: Int? = null)

private const val UNFOLLOWED_STATUS = 599

private val holdRetriedStatuses = Interceptor { chain ->
    val response = chain.proceed(chain.request())
    val retried = response.code == HttpURLConnection.HTTP_CLIENT_TIMEOUT ||
        response.code == HttpURLConnection.HTTP_UNAVAILABLE
    val held = chain.request().tag(HeldStatus::class.java)
    if (!retried || held == null) {
        response
    } else {
        held.code = response.code
        response.newBuilder().code(UNFOLLOWED_STATUS).build()
    }
}

internal fun newOkHttpClient(): OkHttpClient = OkHttpClient.Builder()
    .protocols(listOf(Protocol.HTTP_1_1))
    .retryOnConnectionFailure(false)
    .followRedirects(false)
    .followSslRedirects(false)
    .cookieJar(CookieJar.NO_COOKIES)
    .cache(null)
    .authenticator(Authenticator.NONE)
    .proxyAuthenticator(Authenticator.NONE)
    .readTimeout(0, TimeUnit.MILLISECONDS)
    .writeTimeout(0, TimeUnit.MILLISECONDS)
    .callTimeout(0, TimeUnit.MILLISECONDS)
    .addNetworkInterceptor(holdRetriedStatuses)
    .build()

internal class OkHttpExchange(
    private val client: OkHttpClient,
    private val data: HttpRequestData,
    private val executor: Executor,
    private val released: (HttpExchange) -> Unit,
) : HttpExchange() {
    private val lock = ReentrantLock()
    private val changed = lock.newCondition()
    private var paused = data.paused
    private var cancelled = false
    private var stranded = false
    private var call: Call? = null

    override fun start() {
        executor.execute {
            try {
                run()
            } finally {
                released(this)
            }
        }
    }

    override fun cancel() {
        val active = lock.withLock {
            cancelled = true
            changed.signalAll()
            call.also { call = null }
        } ?: return
        cancelLater(active)
    }

    override fun networkChanged() {
        val active = lock.withLock {
            val open = call ?: return
            stranded = true
            if (paused) {
                return
            }
            call = null
            open
        }
        cancelLater(active)
    }

    private fun cancelLater(active: Call) {
        try {
            executor.execute { active.cancel() }
        } catch (_: RejectedExecutionException) {
        }
    }

    override fun pause() {
        lock.withLock { paused = true }
    }

    override fun resume() {
        lock.withLock {
            paused = false
            changed.signalAll()
        }
    }

    private fun isCancelled(): Boolean = lock.withLock { cancelled }

    private fun awaitResume(): Boolean = lock.withLock {
        while (paused && !cancelled) {
            changed.await()
        }
        if (stranded && !cancelled) {
            throw IOException(HttpEvents.NETWORK_CHANGED)
        }
        !cancelled
    }

    private fun checkStranded() {
        if (lock.withLock { stranded }) {
            throw IOException(HttpEvents.NETWORK_CHANGED)
        }
    }

    private fun attach(candidate: Call): Boolean = lock.withLock {
        if (!cancelled) {
            call = candidate
        }
        !cancelled
    }

    private fun run() {
        var opened: Call? = null
        var response: Response? = null
        var reusable = false
        try {
            val held = HeldStatus()
            val candidate = client.newBuilder()
                .connectTimeout(data.connectTimeoutMillis.toLong(), TimeUnit.MILLISECONDS)
                .build()
                .newCall(request(held))
            opened = candidate
            if (!attach(candidate)) {
                return
            }
            val answer = candidate.execute()
            response = answer
            if (isCancelled()) {
                return
            }
            respond(answer, held.code ?: answer.code)
            if (data.method != "HEAD" && !read(answer)) {
                return
            }
            checkStranded()
            reusable = true
            HttpEvents.onFinished(data.id)
        } catch (error: SocketTimeoutException) {
            fail(HttpEvents.FAILURE_TIMEOUT, error)
        } catch (error: SSLException) {
            fail(HttpEvents.FAILURE_TLS, error)
        } catch (error: IOException) {
            fail(HttpEvents.FAILURE_OTHER, error)
        } catch (error: RuntimeException) {
            fail(HttpEvents.FAILURE_OTHER, error)
        } finally {
            lock.withLock { call = null }
            if (!reusable) {
                opened?.cancel()
            }
            response?.close()
        }
    }

    private fun fail(failure: Int, error: Exception) {
        val (ignored, moved) = lock.withLock { cancelled to stranded }
        if (ignored) {
            return
        }
        if (moved) {
            HttpEvents.failed(data.id, HttpEvents.FAILURE_OTHER, IOException(HttpEvents.NETWORK_CHANGED, error))
        } else {
            HttpEvents.failed(data.id, failure, error)
        }
    }

    private fun request(held: HeldStatus): Request {
        val headers = Headers.Builder()
        for ((name, value) in data.headers) {
            headers.addUnsafeNonAscii(name, value)
        }
        if (headers["User-Agent"] == null) {
            System.getProperty("http.agent")?.let { headers.addUnsafeNonAscii("User-Agent", it) }
        }
        val body = data.body ?: if (data.method == "POST") ByteArray(0) else null
        return Request.Builder()
            .url(data.url)
            .headers(headers.build())
            .method(data.method, body?.toRequestBody())
            .tag(HeldStatus::class.java, held)
            .build()
    }

    private fun respond(source: Response, status: Int) {
        val redirect = if (status in 300..399) {
            source.header("Location")?.let { URL(URL(data.url), it).toString() }
        } else {
            null
        }
        HttpEvents.response(data.id, status, source.protocol.toString(), source.headers.toList(), redirect)
    }

    private fun read(source: Response): Boolean {
        if (!awaitResume()) {
            return false
        }
        val input = source.body.byteStream()
        val buffer = ByteArray(READ_BYTES)
        while (awaitResume()) {
            val count = input.read(buffer)
            if (count < 0) {
                return true
            }
            if (isCancelled()) {
                return false
            }
            HttpEvents.onArray(data.id, buffer, count)
        }
        return false
    }

    private companion object {
        const val READ_BYTES = 65536
    }
}
