package cat.lux.port

import android.os.Build
import android.view.Surface

public object LuxFrameRate {
    @JvmStatic
    public fun request(surface: Surface, framesPerSecond: Float, allowBlankingSwitch: Boolean): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R || !surface.isValid) {
            return false
        }
        val compatibility =
            if (framesPerSecond > 0f) {
                Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE
            } else {
                Surface.FRAME_RATE_COMPATIBILITY_DEFAULT
            }
        return try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                val strategy =
                    if (allowBlankingSwitch) {
                        Surface.CHANGE_FRAME_RATE_ALWAYS
                    } else {
                        Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS
                    }
                surface.setFrameRate(framesPerSecond, compatibility, strategy)
            } else {
                surface.setFrameRate(framesPerSecond, compatibility)
            }
            true
        } catch (_: IllegalArgumentException) {
            false
        } catch (_: IllegalStateException) {
            false
        }
    }
}
