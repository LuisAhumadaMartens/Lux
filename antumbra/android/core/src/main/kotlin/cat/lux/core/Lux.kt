package cat.lux.core

object Lux {
    @JvmStatic
    fun apiVersion(): Int = LuxNative.apiVersion()

    @JvmStatic
    fun supportsApiVersion(requested: Int): Boolean =
        LuxNative.negotiateVersion(requested) == requested
}
