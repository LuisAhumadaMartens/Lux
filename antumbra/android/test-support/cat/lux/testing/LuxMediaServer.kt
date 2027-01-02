package cat.lux.testing

import java.io.BufferedReader
import java.io.IOException
import java.io.OutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import kotlin.concurrent.thread

internal class LuxMediaServer @JvmOverloads constructor(
    private val files: Map<String, ByteArray>,
    private val stallFirstGetOf: String? = null,
) : AutoCloseable {
    private val socket = ServerSocket(0, BACKLOG, InetAddress.getByName(HOST))
    private val stalled = CountDownLatch(1)
    private val closing = CountDownLatch(1)
    private val stalledPathGets = AtomicInteger()

    val stalledPathGetCount: Int
        get() = stalledPathGets.get()

    init {
        thread(isDaemon = true, name = "lux-media-server") {
            while (!socket.isClosed) {
                val client = try {
                    socket.accept()
                } catch (closed: IOException) {
                    break
                }
                thread(isDaemon = true) { serve(client) }
            }
        }
    }

    fun url(path: String): String = "http://$HOST:${socket.localPort}$path"

    fun awaitStalledResponse(timeoutMillis: Long): Boolean =
        stalled.await(timeoutMillis, TimeUnit.MILLISECONDS)

    override fun close() {
        closing.countDown()
        socket.close()
    }

    private fun serve(client: Socket) {
        try {
            client.use {
                respond(it.getInputStream().bufferedReader(Charsets.ISO_8859_1), it.getOutputStream())
            }
        } catch (dropped: IOException) {
            return
        }
    }

    private fun respond(request: BufferedReader, response: OutputStream) {
        val start = request.readLine()?.split(' ') ?: return
        if (start.size < 2) {
            return
        }
        var range: MatchResult? = null
        var origin: String? = null
        while (true) {
            val line = request.readLine()
            if (line.isNullOrEmpty()) {
                break
            }
            if (line.startsWith("Range:", ignoreCase = true)) {
                range = RANGE.find(line)
            }
            if (line.startsWith("Origin:", ignoreCase = true)) {
                origin = line.substringAfter(':').trim()
            }
        }
        val access = origin?.let {
            listOf(
                "Access-Control-Allow-Origin: $it",
                "Access-Control-Allow-Credentials: true",
                "Access-Control-Allow-Private-Network: true",
                "Access-Control-Allow-Headers: *",
            )
        }.orEmpty()
        if (start[0] == "OPTIONS") {
            response.head("204 No Content", 0, access)
            return
        }
        val body = files[start[1]]
        if (body == null) {
            response.head("404 Not Found", 0, access)
            return
        }
        var first = 0
        var last = body.size - 1
        var status = "200 OK"
        val type = when {
            start[1].endsWith(".m3u8") -> "application/vnd.apple.mpegurl"
            start[1].endsWith(".mpd") -> "application/dash+xml"
            start[1].endsWith(".vtt") -> "text/vtt"
            start[1].endsWith(".xml") -> "text/xml"
            else -> "video/mp4"
        }
        val headers = mutableListOf("Accept-Ranges: bytes", "Content-Type: $type")
        headers.addAll(access)
        if (range != null) {
            first = range.groupValues[1].toInt()
            range.groupValues[2].toIntOrNull()?.let { last = minOf(it, last) }
            if (first > last) {
                response.head("416 Range Not Satisfiable", 0, listOf("Content-Range: bytes */${body.size}"))
                return
            }
            status = "206 Partial Content"
            headers.add("Content-Range: bytes $first-$last/${body.size}")
        }
        response.head(status, last - first + 1, headers)
        if (start[0] == "HEAD") {
            return
        }
        if (start[0] == "GET" && start[1] == stallFirstGetOf &&
            stalledPathGets.incrementAndGet() == 1
        ) {
            stalled.countDown()
            closing.await()
            return
        }
        response.write(body, first, last - first + 1)
        response.flush()
    }

    private fun OutputStream.head(status: String, length: Int, headers: List<String>) {
        val lines = listOf("HTTP/1.1 $status", "Content-Length: $length", "Connection: close") + headers
        write(lines.joinToString(separator = "\r\n", postfix = "\r\n\r\n").toByteArray(Charsets.ISO_8859_1))
        flush()
    }

    private companion object {
        const val HOST = "127.0.0.1"
        const val BACKLOG = 16
        val RANGE = Regex("bytes=(\\d+)-(\\d*)")
    }
}
