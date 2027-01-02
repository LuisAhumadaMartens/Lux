package cat.lux.core

import android.net.Uri
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.Executors

internal class AssetHttpTransport(private val files: Map<String, ByteArray>) :
    LuxHttpTransport,
    AutoCloseable {
    private val executor = Executors.newSingleThreadExecutor()

    val requests = CopyOnWriteArrayList<LuxHttpRequest>()

    val failures = CopyOnWriteArrayList<Throwable>()

    override fun start(request: LuxHttpRequest, exchange: LuxHttpExchange): LuxHttpTask {
        requests.add(request)
        val running = executor.submit {
            runCatching { serve(request, exchange) }.onFailure { failures.add(it) }
        }
        return object : LuxHttpTask {
            override fun cancel() {
                running.cancel(false)
            }

            override fun pause() = Unit

            override fun resume() = Unit
        }
    }

    private fun serve(request: LuxHttpRequest, exchange: LuxHttpExchange) {
        val content = files[Uri.parse(request.url).path]
        if (content == null) {
            respond(exchange, NOT_FOUND, 0, emptyList())
            exchange.finish()
            return
        }
        val range = request.range
        val first = range?.offset?.toInt() ?: 0
        if (first >= content.size) {
            respond(exchange, RANGE_NOT_SATISFIABLE, 0, listOf(LuxHttpHeader("Content-Range", "bytes */${content.size}")))
            exchange.finish()
            return
        }
        val count = range?.length?.let { minOf(it, (content.size - first).toLong()).toInt() } ?: (content.size - first)
        val headers = mutableListOf(LuxHttpHeader("Accept-Ranges", "bytes"))
        if (range != null) {
            headers.add(LuxHttpHeader("Content-Range", "bytes $first-${first + count - 1}/${content.size}"))
        }
        respond(exchange, if (range == null) OK else PARTIAL_CONTENT, count, headers)
        if (request.method != LuxHttpMethod.Head) {
            exchange.receive(content, first, count)
        }
        exchange.finish()
    }

    private fun respond(exchange: LuxHttpExchange, status: Int, length: Int, headers: List<LuxHttpHeader>) {
        exchange.respond(
            LuxHttpResponse(
                status = status,
                headers = headers + LuxHttpHeader("Content-Length", length.toString()),
                protocol = LuxHttpProtocol.Http11,
                isBuffered = true,
            ),
        )
    }

    override fun close() {
        executor.shutdownNow()
    }

    private companion object {
        const val OK = 200
        const val PARTIAL_CONTENT = 206
        const val NOT_FOUND = 404
        const val RANGE_NOT_SATISFIABLE = 416
    }
}
