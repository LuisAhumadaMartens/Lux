package cat.lux.core

object Lux {
    init {
        System.loadLibrary("lux")
    }

    @JvmStatic
    fun apiVersion(): Int = nativeApiVersion()

    @JvmStatic
    private external fun nativeApiVersion(): Int
}
