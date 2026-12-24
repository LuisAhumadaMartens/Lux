package cat.lux.core

public object Lux {
    @JvmStatic
    public fun apiVersion(): Int = LuxNative.apiVersion()

    @JvmStatic
    public fun supportsApiVersion(requested: Int): Boolean =
        LuxNative.negotiateVersion(requested) == requested
}
