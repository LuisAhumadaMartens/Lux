package cat.lux.penumbra.net

import java.nio.ByteBuffer

internal object HttpEvents {
    const val FAILURE_OTHER = 0
    const val FAILURE_TIMEOUT = 1
    const val FAILURE_TLS = 2
    const val NETWORK_CHANGED = "the default network changed"

    fun response(id: Long, status: Int, protocol: String, headers: List<Pair<String, String>>, redirectUrl: String?) {
        val flat = ArrayList<ByteArray>(headers.size * 2)
        for ((name, value) in headers) {
            flat.add(name.toByteArray(Charsets.UTF_8))
            flat.add(value.toByteArray(Charsets.UTF_8))
        }
        onResponse(
            id,
            status,
            protocol.toByteArray(Charsets.UTF_8),
            flat.toTypedArray(),
            redirectUrl?.toByteArray(Charsets.UTF_8),
        )
    }

    fun failed(id: Long, failure: Int, error: Throwable) {
        onFailed(id, failure, error.toString().toByteArray(Charsets.UTF_8))
    }

    @JvmStatic
    external fun onResponse(
        id: Long,
        status: Int,
        protocol: ByteArray,
        headers: Array<ByteArray>,
        redirectUrl: ByteArray?,
    )

    @JvmStatic
    external fun onArray(id: Long, data: ByteArray, length: Int)

    @JvmStatic
    external fun onBuffer(id: Long, data: ByteBuffer, length: Int)

    @JvmStatic
    external fun onFinished(id: Long)

    @JvmStatic
    external fun onFailed(id: Long, failure: Int, detail: ByteArray)
}
