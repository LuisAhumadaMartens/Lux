package cat.lux.penumbra.nettests

import android.content.Context

object NativeTests {
    init {
        System.loadLibrary("lux_android_network_tests")
    }

    @JvmStatic
    external fun initialise(context: Context)

    @JvmStatic
    external fun runNativeTests(): String

    @JvmStatic
    external fun startServer(): Int

    @JvmStatic
    external fun serverTargets(): String

    @JvmStatic
    external fun stopServer()

    @JvmStatic
    external fun startStalledFetch(stack: Int): String

    @JvmStatic
    external fun awaitStalledFetch(): String

    @JvmStatic
    external fun fetch(stack: Int, url: String): String

    @JvmStatic
    external fun fetchTwice(stack: Int, url: String): String

    @JvmStatic
    external fun fetchWithCookie(stack: Int, url: String, cookie: String): String
}
