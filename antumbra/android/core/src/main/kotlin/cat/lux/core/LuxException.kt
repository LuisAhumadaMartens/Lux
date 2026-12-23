package cat.lux.core

import cat.lux.LuxStatus

class LuxException internal constructor(val statusCode: Int) :
    RuntimeException("Lux call failed with ${describe(statusCode)}") {

    val status: LuxStatus?
        get() = LuxStatus.entries.firstOrNull { it.value == statusCode }

    private companion object {
        fun describe(code: Int): String =
            LuxStatus.entries.firstOrNull { it.value == code }?.name ?: "status $code"
    }
}
