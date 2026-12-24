package cat.lux.penumbra.net

internal abstract class HttpExchange {
    abstract fun start()

    abstract fun cancel()

    abstract fun pause()

    abstract fun resume()

    abstract fun networkChanged()
}
