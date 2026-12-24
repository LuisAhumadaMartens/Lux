package cat.lux.core

import kotlinx.coroutines.channels.SendChannel

internal class LuxSignal<T>(private val enable: (Boolean) -> Unit) {
    private val channels = mutableListOf<SendChannel<T>>()

    val active: Boolean
        get() = channels.isNotEmpty()

    fun add(channel: SendChannel<T>) {
        if (channels.isEmpty()) {
            enable(true)
        }
        channels.add(channel)
    }

    fun remove(channel: SendChannel<T>) {
        if (channels.remove(channel) && channels.isEmpty()) {
            enable(false)
        }
    }

    fun emit(value: T) {
        channels.toList().forEach { it.trySend(value) }
    }

    fun close() {
        val closing = channels.toList()
        channels.clear()
        closing.forEach { it.close() }
    }
}
