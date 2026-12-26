package cat.lux.session

import cat.lux.core.LuxPlaybackState

internal data class AspectRatio(val width: Int, val height: Int)

internal fun pictureInPictureAspect(width: Int, height: Int): AspectRatio {
    if (width <= 0 || height <= 0) {
        return AspectRatio(16, 9)
    }
    val wide = width.toLong() * ASPECT_DENOMINATOR
    val tall = height.toLong() * ASPECT_DENOMINATOR
    return when {
        wide > height.toLong() * ASPECT_LIMIT -> AspectRatio(ASPECT_LIMIT, ASPECT_DENOMINATOR)
        tall > width.toLong() * ASPECT_LIMIT -> AspectRatio(ASPECT_DENOMINATOR, ASPECT_LIMIT)
        else -> AspectRatio(width, height)
    }
}

internal class HeldRequest {
    private var held = false

    fun hold() {
        held = true
    }

    fun drop() {
        held = false
    }

    fun onPlaybackState(state: LuxPlaybackState) {
        if (state.source.isEmpty() || state.error != null) {
            drop()
        }
    }

    fun release(): Boolean = held.also { held = false }
}

internal fun entersAutomatically(
    state: LuxPlaybackState,
    enabled: Boolean,
    autoEnter: Boolean,
    adBreakActive: Boolean,
): Boolean =
    enabled && autoEnter && !adBreakActive && state.source.isNotEmpty() && !state.paused && state.error == null

private const val ASPECT_LIMIT = 239
private const val ASPECT_DENOMINATOR = 100
