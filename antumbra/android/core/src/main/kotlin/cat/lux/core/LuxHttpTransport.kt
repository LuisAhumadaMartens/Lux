package cat.lux.core

import cat.lux.LuxStatus

public enum class LuxHttpMethod(internal val value: Int) {
    Get(0),
    Head(1),
    Post(2),
}

public enum class LuxHttpRequestClass(internal val value: Int) {
    Manifest(0),
    Licence(1),
    Initialisation(2),
    Media(3),
    Prefetch(4),
}

public enum class LuxHttpPriority(internal val value: Int) {
    Low(0),
    Normal(1),
    High(2),
}

public enum class LuxHttpProtocol(internal val value: Int) {
    Unknown(0),
    Http10(1),
    Http11(2),
    Http2(3),
    Http3(4),
}

public enum class LuxHttpFailure(internal val value: Int) {
    Connection(0),
    Timeout(1),
    Tls(2),
    Redirect(3),
    InvalidRequest(4),
}

public class LuxHttpHeader(
    public val name: String,
    public val value: String,
)

public class LuxHttpByteRange(
    public val offset: Long,
    public val length: Long?,
)

public class LuxHttpRequest internal constructor(
    public val method: LuxHttpMethod,
    public val requestClass: LuxHttpRequestClass,
    public val priority: LuxHttpPriority,
    public val url: String,
    public val headers: List<LuxHttpHeader>,
    public val body: ByteArray,
    public val range: LuxHttpByteRange?,
    public val includesCredentials: Boolean,
    public val allowsHttpsDowngrade: Boolean,
    public val maximumRedirects: Int,
    public val connectTimeoutMillis: Long,
)

public class LuxHttpResponse @JvmOverloads constructor(
    public val status: Int,
    public val headers: List<LuxHttpHeader> = emptyList(),
    public val finalUrl: String? = null,
    public val protocol: LuxHttpProtocol = LuxHttpProtocol.Unknown,
    public val isBuffered: Boolean = false,
)

public interface LuxHttpTask {
    public fun cancel()

    public fun pause()

    public fun resume()
}

public fun interface LuxHttpTransport {
    public fun start(request: LuxHttpRequest, exchange: LuxHttpExchange): LuxHttpTask
}

public class LuxHttpExchange internal constructor(
    private val handle: Long,
    private val adapter: LuxHttpTransportAdapter,
) {
    public fun respond(response: LuxHttpResponse): Boolean = adapter.respond(handle, response)

    @JvmOverloads
    public fun receive(data: ByteArray, offset: Int = 0, length: Int = data.size - offset): Boolean {
        require(offset >= 0 && length >= 0 && length <= data.size - offset) { "range outside the array" }
        return adapter.receive(handle, data, offset, length)
    }

    public fun finish(): Boolean = adapter.finish(handle)

    public fun fail(failure: LuxHttpFailure): Boolean = adapter.fail(handle, failure)
}

internal interface LuxHttpDeliveries {
    fun respond(
        request: Long,
        status: Int,
        protocol: Int,
        buffered: Boolean,
        finalUrl: ByteArray,
        headers: Array<ByteArray>,
    ): Int

    fun receive(request: Long, data: ByteArray, offset: Int, length: Int): Int

    fun finish(request: Long): Int

    fun fail(request: Long, failure: Int): Int
}

internal object NativeHttpDeliveries : LuxHttpDeliveries {
    override fun respond(
        request: Long,
        status: Int,
        protocol: Int,
        buffered: Boolean,
        finalUrl: ByteArray,
        headers: Array<ByteArray>,
    ): Int = LuxNative.httpRespond(request, status, protocol, buffered, finalUrl, headers)

    override fun receive(request: Long, data: ByteArray, offset: Int, length: Int): Int =
        LuxNative.httpReceive(request, data, offset, length)

    override fun finish(request: Long): Int = LuxNative.httpFinish(request)

    override fun fail(request: Long, failure: Int): Int = LuxNative.httpFail(request, failure)
}

internal class LuxHttpTransportAdapter(
    private val transport: LuxHttpTransport,
    private val deliveries: LuxHttpDeliveries = NativeHttpDeliveries,
) {
    private val lock = Any()
    private val open = HashSet<Long>()
    private val cancelled = HashSet<Long>()
    private val tasks = HashMap<Long, LuxHttpTask>()

    fun start(
        handle: Long,
        method: Int,
        requestClass: Int,
        priority: Int,
        url: ByteArray,
        headers: Array<ByteArray>,
        body: ByteArray,
        rangeOffset: Long,
        rangeLength: Long,
        flags: Int,
        maximumRedirects: Int,
        connectTimeoutMillis: Long,
    ) {
        synchronized(lock) {
            if (cancelled.remove(handle)) {
                return
            }
            open.add(handle)
        }
        val range =
            if (flags and FLAG_RANGE == 0) {
                null
            } else {
                LuxHttpByteRange(rangeOffset, rangeLength.takeIf { flags and FLAG_RANGE_LENGTH != 0 })
            }
        val request = LuxHttpRequest(
            method = LuxHttpMethod.entries.firstOrNull { it.value == method } ?: LuxHttpMethod.Get,
            requestClass = LuxHttpRequestClass.entries.firstOrNull { it.value == requestClass }
                ?: LuxHttpRequestClass.Media,
            priority = LuxHttpPriority.entries.firstOrNull { it.value == priority } ?: LuxHttpPriority.Normal,
            url = url.decodeToString(),
            headers = List(headers.size / 2) {
                LuxHttpHeader(headers[2 * it].decodeToString(), headers[2 * it + 1].decodeToString())
            },
            body = body,
            range = range,
            includesCredentials = flags and FLAG_CREDENTIALS != 0,
            allowsHttpsDowngrade = flags and FLAG_DOWNGRADE != 0,
            maximumRedirects = maximumRedirects,
            connectTimeoutMillis = connectTimeoutMillis,
        )
        var started: LuxHttpTask? = null
        try {
            started = transport.start(request, LuxHttpExchange(handle, this))
        } finally {
            if (started == null) {
                ended(handle)
            }
        }
        val task = started ?: return
        val cancelNow = synchronized(lock) {
            if (handle in open) {
                tasks[handle] = task
            }
            cancelled.remove(handle)
        }
        if (cancelNow) {
            task.cancel()
        }
    }

    fun cancel(handle: Long) {
        val task = synchronized(lock) {
            open.remove(handle)
            val running = tasks.remove(handle)
            if (running == null) {
                cancelled.add(handle)
            }
            running
        }
        task?.cancel()
    }

    fun pause(handle: Long) {
        task(handle)?.pause()
    }

    fun resume(handle: Long) {
        task(handle)?.resume()
    }

    fun respond(handle: Long, response: LuxHttpResponse): Boolean {
        val headers = Array(response.headers.size * 2) {
            val header = response.headers[it / 2]
            (if (it % 2 == 0) header.name else header.value).encodeToByteArray()
        }
        return delivered(
            handle,
            deliveries.respond(
                handle,
                response.status,
                response.protocol.value,
                response.isBuffered,
                response.finalUrl.orEmpty().encodeToByteArray(),
                headers,
            ),
        )
    }

    fun receive(handle: Long, data: ByteArray, offset: Int, length: Int): Boolean =
        delivered(handle, deliveries.receive(handle, data, offset, length))

    fun finish(handle: Long): Boolean {
        val accepted = delivered(handle, deliveries.finish(handle))
        if (accepted) {
            ended(handle)
        }
        return accepted
    }

    fun fail(handle: Long, failure: LuxHttpFailure): Boolean {
        val accepted = delivered(handle, deliveries.fail(handle, failure.value))
        if (accepted) {
            ended(handle)
        }
        return accepted
    }

    private fun delivered(handle: Long, status: Int): Boolean {
        if (status == LuxStatus.Ok.value) {
            return true
        }
        if (status == LuxStatus.InvalidHandle.value) {
            ended(handle)
            return false
        }
        if (synchronized(lock) { handle !in open }) {
            return false
        }
        throw LuxException(status)
    }

    private fun ended(handle: Long) {
        synchronized(lock) {
            open.remove(handle)
            tasks.remove(handle)
        }
    }

    private fun task(handle: Long): LuxHttpTask? = synchronized(lock) { tasks[handle] }

    private companion object {
        const val FLAG_RANGE = 1
        const val FLAG_RANGE_LENGTH = 2
        const val FLAG_CREDENTIALS = 4
        const val FLAG_DOWNGRADE = 8
    }
}
