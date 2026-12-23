package cat.lux.penumbra.net

import android.net.http.HttpEngine
import android.net.http.HttpException
import android.net.http.NetworkException
import android.net.http.UploadDataProvider
import android.net.http.UploadDataSink
import android.net.http.UrlRequest
import android.net.http.UrlResponseInfo
import java.io.IOException
import java.nio.ByteBuffer
import java.util.concurrent.Executor

internal class EngineExchange(
    engine: HttpEngine,
    private val data: HttpRequestData,
    executor: Executor,
    private val released: (HttpExchange) -> Unit,
) : HttpExchange() {
    private val lock = Any()
    private val buffer: ByteBuffer = ByteBuffer.allocateDirect(READ_BYTES)
    private var paused = data.paused
    private var readDeferred = false
    private var started = false
    private var cancelled = false
    private var stranded = false
    private val request: UrlRequest = build(engine, executor)

    override fun start() {
        synchronized(lock) {
            request.start()
            started = true
        }
    }

    override fun cancel() {
        synchronized(lock) {
            cancelled = true
        }
        request.cancel()
    }

    override fun pause() {
        synchronized(lock) {
            paused = true
        }
    }

    override fun resume() {
        synchronized(lock) {
            paused = false
            if (stranded) {
                request.cancel()
            } else if (readDeferred && !cancelled) {
                readDeferred = false
                request.read(buffer)
            }
        }
    }

    override fun networkChanged() {
        synchronized(lock) {
            if (!started) {
                return
            }
            stranded = true
            if (!paused) {
                request.cancel()
            }
        }
    }

    private fun readNext() {
        synchronized(lock) {
            if (cancelled || stranded) {
                return
            }
            if (paused) {
                readDeferred = true
            } else {
                request.read(buffer)
            }
        }
    }

    private fun report(info: UrlResponseInfo, redirectUrl: String?) {
        HttpEvents.response(
            data.id,
            info.httpStatusCode,
            info.negotiatedProtocol,
            info.headers.asList.map { it.key to it.value },
            redirectUrl,
        )
    }

    private fun build(engine: HttpEngine, executor: Executor): UrlRequest {
        val callback = object : UrlRequest.Callback {
            override fun onRedirectReceived(request: UrlRequest, info: UrlResponseInfo, newLocationUrl: String) {
                report(info, newLocationUrl)
                request.cancel()
            }

            override fun onResponseStarted(request: UrlRequest, info: UrlResponseInfo) {
                report(info, null)
                readNext()
            }

            override fun onReadCompleted(request: UrlRequest, info: UrlResponseInfo, byteBuffer: ByteBuffer) {
                HttpEvents.onBuffer(data.id, byteBuffer, byteBuffer.position())
                byteBuffer.clear()
                readNext()
            }

            override fun onSucceeded(request: UrlRequest, info: UrlResponseInfo) {
                HttpEvents.onFinished(data.id)
                released(this@EngineExchange)
            }

            override fun onFailed(request: UrlRequest, info: UrlResponseInfo?, error: HttpException) {
                HttpEvents.failed(data.id, classify(error), error)
                released(this@EngineExchange)
            }

            override fun onCanceled(request: UrlRequest, info: UrlResponseInfo?) {
                if (synchronized(lock) { stranded && !cancelled }) {
                    HttpEvents.failed(data.id, HttpEvents.FAILURE_OTHER, IOException(HttpEvents.NETWORK_CHANGED))
                }
                released(this@EngineExchange)
            }
        }
        val builder = engine.newUrlRequestBuilder(data.url, executor, callback)
            .setHttpMethod(data.method)
            .setCacheDisabled(true)
            .setPriority(
                when (data.priority) {
                    0 -> UrlRequest.Builder.REQUEST_PRIORITY_LOWEST
                    2 -> UrlRequest.Builder.REQUEST_PRIORITY_HIGHEST
                    else -> UrlRequest.Builder.REQUEST_PRIORITY_MEDIUM
                },
            )
        for ((name, value) in data.headers) {
            builder.addHeader(name, value)
        }
        val body = data.body
        if (body != null && body.isNotEmpty()) {
            if (data.headers.none { it.first.equals("content-type", ignoreCase = true) }) {
                builder.addHeader("Content-Type", "application/octet-stream")
            }
            builder.setUploadDataProvider(upload(body), executor)
        }
        return builder.build()
    }

    private fun upload(body: ByteArray): UploadDataProvider = object : UploadDataProvider() {
        private var position = 0

        override fun getLength(): Long = body.size.toLong()

        override fun read(uploadDataSink: UploadDataSink, byteBuffer: ByteBuffer) {
            val count = minOf(byteBuffer.remaining(), body.size - position)
            byteBuffer.put(body, position, count)
            position += count
            uploadDataSink.onReadSucceeded(false)
        }

        override fun rewind(uploadDataSink: UploadDataSink) {
            position = 0
            uploadDataSink.onRewindSucceeded()
        }
    }

    private fun classify(error: HttpException): Int {
        if (error is NetworkException &&
            (error.errorCode == NetworkException.ERROR_TIMED_OUT ||
                error.errorCode == NetworkException.ERROR_CONNECTION_TIMED_OUT)
        ) {
            return HttpEvents.FAILURE_TIMEOUT
        }
        val message = error.toString() + (error.cause?.toString() ?: "")
        return if (message.contains("ERR_CERT") || message.contains("ERR_SSL")) {
            HttpEvents.FAILURE_TLS
        } else {
            HttpEvents.FAILURE_OTHER
        }
    }

    private companion object {
        const val READ_BYTES = 65536
    }
}
