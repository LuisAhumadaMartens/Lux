package cat.lux.penumbra.net

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network

internal class NetworkMonitor(context: Context, private val changed: () -> Unit) {
    private val connectivity = context.getSystemService(ConnectivityManager::class.java)
    private val lock = Any()
    private var current: Long? = try {
        connectivity?.activeNetwork?.networkHandle
    } catch (_: SecurityException) {
        null
    }
    private var registered = false

    private val callback = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) {
            defaultNetworkIs(network.networkHandle)
        }
    }

    fun start() {
        val manager = connectivity ?: return
        synchronized(lock) {
            registered = try {
                manager.registerDefaultNetworkCallback(callback)
                true
            } catch (_: RuntimeException) {
                false
            }
        }
    }

    fun stop() {
        val manager = connectivity ?: return
        synchronized(lock) {
            if (registered) {
                registered = false
                manager.unregisterNetworkCallback(callback)
            }
        }
    }

    private fun defaultNetworkIs(handle: Long) {
        val moved = synchronized(lock) {
            val previous = current
            current = handle
            previous != null && previous != handle
        }
        if (moved) {
            changed()
        }
    }
}
