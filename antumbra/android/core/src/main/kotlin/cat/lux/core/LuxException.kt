package cat.lux.core

import cat.lux.LuxStatus

public class LuxException internal constructor(public val statusCode: Int) :
    RuntimeException("Lux call failed with ${describe(statusCode)}") {

    public val status: LuxStatus?
        get() = LuxStatus.entries.firstOrNull { it.value == statusCode }

    private companion object {
        fun describe(code: Int): String =
            LuxStatus.entries.firstOrNull { it.value == code }?.name ?: "status $code"
    }
}

public class LuxPlaybackException internal constructor(public val error: LuxPlayerError?) :
    RuntimeException("Lux could not load the source: ${error?.message.orEmpty()}")

public class LuxPlayException internal constructor(public val result: LuxPlayResult) :
    RuntimeException("Lux rejected play() with $result")
