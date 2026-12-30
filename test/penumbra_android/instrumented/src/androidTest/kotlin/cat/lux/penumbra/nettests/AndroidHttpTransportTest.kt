package cat.lux.penumbra.nettests

import android.net.ConnectivityManager
import android.net.Network
import android.os.Build
import android.os.ParcelFileDescriptor
import android.os.SystemClock
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import java.io.Closeable
import java.io.IOException
import java.net.CookieHandler
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URI
import java.security.KeyPairGenerator
import java.security.KeyStore
import java.security.spec.ECGenParameterSpec
import java.util.Collections
import java.util.concurrent.atomic.AtomicInteger
import javax.net.ssl.KeyManagerFactory
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLSocket
import javax.security.auth.x500.X500Principal
import kotlin.concurrent.thread

private const val HTTP_ENGINE = 1
private const val OKHTTP = 2
private const val MINIMUM_NATIVE_TESTS_PER_STACK = 20
private const val HTTP_ENGINE_API_LEVEL = 34
private const val NETWORK_WAIT_MILLIS = 30_000L
private const val PROXY_WAIT_MILLIS = 30_000L
private const val KEY_ALIAS = "lux-network-tests"

@RunWith(AndroidJUnit4::class)
class AndroidHttpTransportTest {
    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val connectivity =
        instrumentation.targetContext.getSystemService(ConnectivityManager::class.java)
    private val stacks = if (Build.VERSION.SDK_INT >= HTTP_ENGINE_API_LEVEL) {
        listOf(HTTP_ENGINE, OKHTTP)
    } else {
        listOf(OKHTTP)
    }

    @Before
    fun initialise() {
        NativeTests.initialise(instrumentation.targetContext.applicationContext)
    }

    @Test
    fun transportAndDataSourceContractsHoldOnEveryStack() {
        val summary = NativeTests.runNativeTests()
        assertTrue(summary, summary.startsWith("failed=0 "))
        val passed = summary.substringAfter("passed=").substringBefore(' ').toInt()
        assertTrue(summary, passed >= MINIMUM_NATIVE_TESTS_PER_STACK * stacks.size)
    }

    @Test
    fun theSystemProxyCarriesRequestsOnEveryStack() {
        val port = NativeTests.startServer()
        assertTrue(port > 0)
        val url = "http://lux-proxy-test.invalid/fixture"
        try {
            shell("settings put global http_proxy 127.0.0.1:$port")
            awaitProxyPort(port.toString())
            for (stack in stacks) {
                assertEquals("200 through the proxy", NativeTests.fetch(stack, url))
            }
            val ours = NativeTests.serverTargets().lines().filter { "lux-proxy-test.invalid" in it }
            assertEquals(stacks.map { url }, ours)
        } finally {
            shell("settings put global http_proxy :0")
            NativeTests.stopServer()
            awaitDirectRequests()
        }
    }

    @Test
    fun theApplicationsCookieHandlerStaysOutOfMediaRequestsOnEveryStack() {
        val handler = RecordingCookieHandler()
        val previous = CookieHandler.getDefault()
        CookieHandler.setDefault(handler)
        try {
            for (stack in stacks) {
                ScriptedServer(::setCookieThenRedirect).use { server ->
                    assertEquals("200 done", NativeTests.fetch(stack, server.url("/redirect")))
                    assertEquals("200 done", NativeTests.fetch(stack, server.url("/done")))
                    assertEquals(listOf(null, null, null), server.cookies())
                }
                ScriptedServer(::setCookieThenRedirect).use { server ->
                    val url = server.url("/redirect")
                    assertEquals("200 done", NativeTests.fetchWithCookie(stack, url, "media=1"))
                    assertEquals(listOf<String?>("media=1", "media=1"), server.cookies())
                }
            }
            assertEquals(0, handler.calls.get())
        } finally {
            CookieHandler.setDefault(previous)
        }
    }

    @Test
    fun aRetryableStatusIsDeliveredOnceOnEveryStack() {
        for (stack in stacks) {
            for (status in listOf("408 Request Timeout", "503 Service Unavailable")) {
                ScriptedServer { response(status, "busy", "Retry-After: 0") }.use { server ->
                    val expected = "${status.substringBefore(' ')} busy"
                    assertEquals(expected, NativeTests.fetch(stack, server.url("/")))
                    assertEquals(1, server.cookies().size)
                }
            }
        }
    }

    @Test
    fun aRequestLostOnAReusedConnectionIsNotSentAgainByOkHttp() {
        val requests = AtomicInteger()
        ScriptedServer {
            if (requests.getAndIncrement() == 1) null else "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\ndone"
        }.use { server ->
            val (first, second) = NativeTests.fetchTwice(OKHTTP, server.url("/")).split('\n', limit = 2)
            assertEquals("200 done", first)
            assertTrue(second, second.startsWith("UNAVAILABLE "))
            assertEquals(2, server.cookies().size)
        }
    }

    @Test
    fun anUntrustedCertificateIsATlsFailureOnEveryStack() {
        untrustedServer().use { server ->
            thread(isDaemon = true) { acceptUntilClosed(server) }
            for (stack in stacks) {
                val result = NativeTests.fetch(stack, "https://localhost:${server.localPort}/")
                assertTrue(result, result.startsWith("UNAUTHENTICATED "))
            }
        }
    }

    @Test
    fun aNewDefaultNetworkFailsRequestsInFlightSoTheyCanBeRetried() {
        for (stack in stacks) {
            val before = connectivity.activeNetwork
            assumeTrue("the device has no network to move away from", before != null)
            assertEquals("", NativeTests.startStalledFetch(stack))
            try {
                shell("svc wifi disable")
                shell("svc data disable")
                awaitNetwork { it != before }
                shell("svc wifi enable")
                shell("svc data enable")
                awaitNetwork { it != null && it != before }
                val result = NativeTests.awaitStalledFetch()
                assertTrue(result, result.startsWith("UNAVAILABLE "))
                if (stack == OKHTTP) {
                    assertTrue(result, result.contains("the default network changed"))
                }
            } finally {
                shell("svc wifi enable")
                shell("svc data enable")
                NativeTests.stopServer()
            }
        }
    }

    private fun awaitNetwork(reached: (Network?) -> Boolean) {
        val deadline = SystemClock.elapsedRealtime() + NETWORK_WAIT_MILLIS
        while (!reached(connectivity.activeNetwork)) {
            assumeTrue("this device cannot switch networks", SystemClock.elapsedRealtime() < deadline)
            SystemClock.sleep(100)
        }
    }

    private fun shell(command: String) {
        val output = instrumentation.uiAutomation.executeShellCommand(command)
        ParcelFileDescriptor.AutoCloseInputStream(output).use { it.readBytes() }
    }

    private fun awaitProxyPort(port: String) {
        val deadline = SystemClock.elapsedRealtime() + PROXY_WAIT_MILLIS
        while (System.getProperty("http.proxyPort") != port) {
            assertTrue("the proxy never reached the app", SystemClock.elapsedRealtime() < deadline)
            SystemClock.sleep(100)
        }
    }

    private fun awaitDirectRequests() {
        val deadline = SystemClock.elapsedRealtime() + PROXY_WAIT_MILLIS
        ScriptedServer { response("200 OK", "direct") }.use { server ->
            val url = server.url("/direct")
            while (stacks.any { NativeTests.fetch(it, url) != "200 direct" }) {
                assertTrue("the proxy never left the app", SystemClock.elapsedRealtime() < deadline)
                SystemClock.sleep(100)
            }
        }
    }

    private fun response(status: String, body: String, vararg headers: String): String {
        val extra = headers.joinToString("") { "$it\r\n" }
        return "HTTP/1.1 $status\r\n${extra}Content-Length: ${body.length}\r\nConnection: close\r\n\r\n$body"
    }

    private fun setCookieThenRedirect(target: String): String =
        if (target == "/redirect") {
            response("302 Found", "", "Location: /done", "Set-Cookie: session=server; Path=/")
        } else {
            response("200 OK", "done", "Set-Cookie: session=server; Path=/")
        }

    private fun untrustedServer(): ServerSocket {
        val generator = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_EC, "AndroidKeyStore")
        generator.initialize(
            KeyGenParameterSpec.Builder(KEY_ALIAS, KeyProperties.PURPOSE_SIGN)
                .setAlgorithmParameterSpec(ECGenParameterSpec("secp256r1"))
                .setCertificateSubject(X500Principal("CN=localhost"))
                .setDigests(
                    KeyProperties.DIGEST_NONE,
                    KeyProperties.DIGEST_SHA256,
                    KeyProperties.DIGEST_SHA384,
                )
                .build(),
        )
        generator.generateKeyPair()
        val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        val keys = KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm())
        keys.init(store, null)
        val context = SSLContext.getInstance("TLS")
        context.init(keys.keyManagers, null, null)
        return context.serverSocketFactory.createServerSocket(0, 4, InetAddress.getByName("127.0.0.1"))
    }

    private fun acceptUntilClosed(server: ServerSocket) {
        while (!server.isClosed) {
            try {
                (server.accept() as SSLSocket).use { it.startHandshake() }
            } catch (ignored: IOException) {
                continue
            }
        }
    }
}

private class RecordingCookieHandler : CookieHandler() {
    val calls = AtomicInteger()

    override fun get(uri: URI, requestHeaders: Map<String, List<String>>): Map<String, List<String>> {
        calls.incrementAndGet()
        return mapOf("Cookie" to listOf("application=secret"))
    }

    override fun put(uri: URI, responseHeaders: Map<String, List<String>>) {
        calls.incrementAndGet()
    }
}

private class ScriptedServer(private val answer: (String) -> String?) : Closeable {
    private val socket = ServerSocket(0, 8, InetAddress.getByName("127.0.0.1"))
    private val received = Collections.synchronizedList(ArrayList<String?>())

    init {
        thread(isDaemon = true) {
            while (!socket.isClosed) {
                try {
                    socket.accept().use(::serve)
                } catch (ignored: IOException) {
                    continue
                }
            }
        }
    }

    fun url(target: String): String = "http://localhost:${socket.localPort}$target"

    fun cookies(): List<String?> = received.toList()

    override fun close() {
        socket.close()
    }

    private fun serve(connection: Socket) {
        val lines = connection.getInputStream().bufferedReader(Charsets.ISO_8859_1)
        do {
            val target = lines.readLine()?.split(' ')?.getOrNull(1) ?: return
            var cookie: String? = null
            while (true) {
                val line = lines.readLine() ?: return
                if (line.isEmpty()) {
                    break
                }
                if (line.startsWith("Cookie:", ignoreCase = true)) {
                    cookie = line.substringAfter(':').trim()
                }
            }
            received.add(cookie)
            val reply = answer(target) ?: return
            connection.getOutputStream().apply {
                write(reply.toByteArray(Charsets.ISO_8859_1))
                flush()
            }
        } while ("Connection: close" !in reply)
    }
}
