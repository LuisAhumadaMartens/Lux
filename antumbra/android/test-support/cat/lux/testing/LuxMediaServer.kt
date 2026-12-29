package cat.lux.testing

import java.io.BufferedReader
import java.io.IOException
import java.io.OutputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import kotlin.concurrent.thread

internal class LuxMediaServer(private val files: Map<String, ByteArray>) : AutoCloseable {
    private val socket = ServerSocket(0, BACKLOG, InetAddress.getByName(HOST))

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

    override fun close() {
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
        while (true) {
            val line = request.readLine()
            if (line.isNullOrEmpty()) {
                break
            }
            if (line.startsWith("Range:", ignoreCase = true)) {
                range = RANGE.find(line)
            }
        }
        val body = files[start[1]]
        if (body == null) {
            response.head("404 Not Found", 0, emptyList())
            return
        }
        var first = 0
        var last = body.size - 1
        var status = "200 OK"
        val type = when {
            start[1].endsWith(".m3u8") -> "application/vnd.apple.mpegurl"
            start[1].endsWith(".vtt") -> "text/vtt"
            else -> "video/mp4"
        }
        val headers = mutableListOf("Accept-Ranges: bytes", "Content-Type: $type")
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
        if (start[0] != "HEAD") {
            response.write(body, first, last - first + 1)
        }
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
