package cat.lux.core

import cat.lux.LuxStatus
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

private class FakeDeliveries : LuxHttpDeliveries {
    var status = LuxStatus.Ok.value
    var onRespond: (Long) -> Unit = {}
    val calls = mutableListOf<String>()
    var respondedHeaders = emptyList<String>()

    override fun respond(
        request: Long,
        status: Int,
        protocol: Int,
        buffered: Boolean,
        finalUrl: ByteArray,
        headers: Array<ByteArray>,
    ): Int {
        calls.add("respond $request $status $protocol $buffered ${finalUrl.decodeToString()}")
        respondedHeaders = headers.map { it.decodeToString() }
        onRespond(request)
        return this.status
    }

    override fun receive(request: Long, data: ByteArray, offset: Int, length: Int): Int {
        calls.add("receive $request $offset $length")
        return status
    }

    override fun finish(request: Long): Int {
        calls.add("finish $request")
        return status
    }

    override fun fail(request: Long, failure: Int): Int {
        calls.add("fail $request $failure")
        return status
    }
}

private class RecordingTask : LuxHttpTask {
    val calls = mutableListOf<String>()

    override fun cancel() {
        calls.add("cancel")
    }

    override fun pause() {
        calls.add("pause")
    }

    override fun resume() {
        calls.add("resume")
    }
}

class LuxHttpTransportTest {
    private val deliveries = FakeDeliveries()
    private val task = RecordingTask()
    private var request: LuxHttpRequest? = null
    private var exchange: LuxHttpExchange? = null
    private var whileStarting: (LuxHttpExchange) -> Unit = {}
    private val adapter = LuxHttpTransportAdapter(
        { received, answer ->
            request = received
            exchange = answer
            whileStarting(answer)
            task
        },
        deliveries,
    )

    private fun start(handle: Long = HANDLE, flags: Int = 0, method: Int = 0) {
        adapter.start(
            handle,
            method,
            1,
            2,
            "https://example.test/a".encodeToByteArray(),
            arrayOf("Accept".encodeToByteArray(), "*/*".encodeToByteArray()),
            byteArrayOf(7),
            10,
            20,
            flags,
            5,
            1500,
        )
    }

    @Test
    fun aRequestCarriesWhatTheEngineAsksFor() {
        start(flags = 15, method = 2)
        val received = request!!
        assertEquals(LuxHttpMethod.Post, received.method)
        assertEquals(LuxHttpRequestClass.Licence, received.requestClass)
        assertEquals(LuxHttpPriority.High, received.priority)
        assertEquals("https://example.test/a", received.url)
        assertEquals("Accept", received.headers.single().name)
        assertEquals("*/*", received.headers.single().value)
        assertArrayEquals(byteArrayOf(7), received.body)
        assertEquals(10L, received.range!!.offset)
        assertEquals(20L, received.range!!.length)
        assertTrue(received.includesCredentials)
        assertTrue(received.allowsHttpsDowngrade)
        assertEquals(5, received.maximumRedirects)
        assertEquals(1500L, received.connectTimeoutMillis)
    }

    @Test
    fun aRequestWithoutARangeOrALengthSaysSo() {
        start()
        assertNull(request!!.range)
        assertFalse(request!!.includesCredentials)
        start(handle = HANDLE + 1, flags = 1)
        assertEquals(10L, request!!.range!!.offset)
        assertNull(request!!.range!!.length)
    }

    @Test
    fun pauseResumeAndCancelReachTheTask() {
        start()
        adapter.pause(HANDLE)
        adapter.resume(HANDLE)
        adapter.cancel(HANDLE)
        adapter.pause(HANDLE)
        assertEquals(listOf("pause", "resume", "cancel"), task.calls)
    }

    @Test
    fun aCancelDuringStartCancelsTheReturnedTask() {
        whileStarting = { adapter.cancel(HANDLE) }
        start()
        assertEquals(listOf("cancel"), task.calls)
    }

    @Test
    fun aCancelBeforeStartKeepsTheRequestFromTheTransport() {
        adapter.cancel(HANDLE)
        start()
        assertNull(request)
    }

    @Test
    fun answeringDuringStartLeavesNothingToCancel() {
        whileStarting = { answer ->
            assertTrue(answer.respond(LuxHttpResponse(200)))
            assertTrue(answer.finish())
        }
        start()
        adapter.pause(HANDLE)
        assertTrue(task.calls.isEmpty())
    }

    @Test
    fun deliveriesCarryTheResponseAndTheBytes() {
        start()
        val response = LuxHttpResponse(
            status = 206,
            headers = listOf(LuxHttpHeader("Content-Range", "bytes 0-1/2")),
            finalUrl = "https://example.test/b",
            protocol = LuxHttpProtocol.Http2,
            isBuffered = true,
        )
        assertTrue(exchange!!.respond(response))
        assertTrue(exchange!!.receive(byteArrayOf(1, 2, 3), 1))
        assertTrue(exchange!!.fail(LuxHttpFailure.Timeout))
        assertEquals(
            listOf("respond $HANDLE 206 3 true https://example.test/b", "receive $HANDLE 1 2", "fail $HANDLE 1"),
            deliveries.calls,
        )
        assertEquals(listOf("Content-Range", "bytes 0-1/2"), deliveries.respondedHeaders)
    }

    @Test
    fun aDeliveryToAnEndedRequestReturnsFalse() {
        start()
        deliveries.status = LuxStatus.InvalidHandle.value
        assertFalse(exchange!!.finish())
        adapter.pause(HANDLE)
        assertTrue(task.calls.isEmpty())
    }

    @Test
    fun aResponseTheEngineRefusesByCancellingReturnsFalse() {
        start()
        deliveries.status = LuxStatus.InvalidArgument.value
        deliveries.onRespond = { adapter.cancel(it) }
        assertFalse(exchange!!.respond(LuxHttpResponse(200)))
        assertEquals(listOf("cancel"), task.calls)
    }

    @Test
    fun aMalformedDeliveryToAnOpenRequestThrows() {
        start()
        deliveries.status = LuxStatus.InvalidArgument.value
        val thrown = assertThrows(LuxException::class.java) { exchange!!.receive(byteArrayOf(1)) }
        assertEquals(LuxStatus.InvalidArgument, thrown.status)
    }

    @Test
    fun aRangeOutsideTheArrayIsRejected() {
        start()
        assertThrows(IllegalArgumentException::class.java) { exchange!!.receive(byteArrayOf(1), 1, 1) }
        assertThrows(IllegalArgumentException::class.java) { exchange!!.receive(byteArrayOf(1), -1) }
        assertTrue(deliveries.calls.isEmpty())
    }

    @Test
    fun aTransportThatThrowsForgetsTheRequest() {
        whileStarting = { throw IllegalStateException("refused") }
        assertThrows(IllegalStateException::class.java) { start() }
        deliveries.status = LuxStatus.InvalidArgument.value
        assertFalse(adapter.finish(HANDLE))
    }

    private companion object {
        const val HANDLE = 41L
    }
}
