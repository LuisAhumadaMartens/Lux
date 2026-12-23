package cat.lux.port

import android.graphics.SurfaceTexture
import android.view.Surface

class LuxPlaceholderSurface {
    private val texture = SurfaceTexture(false)

    val surface = Surface(texture)

    fun release() {
        surface.release()
        texture.release()
    }
}
