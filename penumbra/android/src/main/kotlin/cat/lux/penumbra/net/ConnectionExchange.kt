package cat.lux.penumbra.net

import java.io.IOException
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URL
import java.util.concurrent.Executor
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.locks.ReentrantLock
import javax.net.ssl.SSLException
import kotlin.concurrent.withLock

internal class ConnectionExchange(
    private val data: HttpRequestData,
    private val executor: Executor,
    private val released: (HttpExchange) -> Unit,
) : HttpExchange() {
    private val lock = ReentrantLock()
    private val changed = lock.newCondition()
    private var paused = data.paused
    private var cancelled = false
    private var stranded = false
    private var connection: HttpURLConnection? = null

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
            connection.also { connection = null }
        } ?: return
        disconnectLater(active)
    }

    override fun networkChanged() {
        val active = lock.withLock {
            val open = connection ?: return
            stranded = true
            if (paused) {
                return
            }
            connection = null
            open
        }
        disconnectLater(active)
    }

    private fun disconnectLater(active: HttpURLConnection) {
        try {
            executor.execute { active.disconnect() }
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

    private fun attach(candidate: HttpURLConnection): Boolean = lock.withLock {
        if (!cancelled) {
            connection = candidate
        }
        !cancelled
    }

    private fun run() {
        var candidate: HttpURLConnection? = null
        var reusable = false
        try {
            val opened = URL(data.url).openConnection() as HttpURLConnection
            candidate = opened
            if (!attach(opened)) {
                return
            }
            configure(opened)
            val status = opened.responseCode
            if (status < 0) {
                throw IOException("the server did not answer with HTTP")
            }
            if (isCancelled()) {
                return
            }
            respond(opened, status)
            if (data.method != "HEAD" && !read(opened, status)) {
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
            lock.withLock { connection = null }
            if (!reusable) {
                candidate?.disconnect()
            }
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

    private fun configure(target: HttpURLConnection) {
        target.instanceFollowRedirects = false
        target.useCaches = false
        target.connectTimeout = data.connectTimeoutMillis
        target.requestMethod = data.method
        for ((name, value) in data.headers) {
            target.addRequestProperty(name, value)
        }
        val body = data.body ?: return
        target.doOutput = true
        target.setFixedLengthStreamingMode(body.size)
        target.outputStream.use { it.write(body) }
    }

    private fun respond(source: HttpURLConnection, status: Int) {
        val headers = ArrayList<Pair<String, String>>()
        var protocol = source.getHeaderField(0)?.substringBefore(' ') ?: ""
        var index = 0
        while (true) {
            val name = source.getHeaderFieldKey(index)
            val value = source.getHeaderField(index) ?: break
            ++index
            when {
                name == null -> Unit
                name.equals("X-Android-Selected-Protocol", ignoreCase = true) -> protocol = value
                name.startsWith("X-Android-", ignoreCase = true) -> Unit
                else -> headers.add(name to value)
            }
        }
        val redirect = if (status in 300..399) {
            source.getHeaderField("Location")?.let { URL(source.url, it).toString() }
        } else {
            null
        }
        HttpEvents.response(data.id, status, protocol, headers, redirect)
    }

    private fun read(source: HttpURLConnection, status: Int): Boolean {
        if (!awaitResume()) {
            return false
        }
        val stream = (if (status >= HttpURLConnection.HTTP_BAD_REQUEST) source.errorStream else source.inputStream)
            ?: return true
        stream.use { input ->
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
        }
        return false
    }

    private companion object {
        const val READ_BYTES = 65536
    }
}
