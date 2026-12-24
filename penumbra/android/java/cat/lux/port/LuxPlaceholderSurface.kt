package cat.lux.port

import android.graphics.SurfaceTexture
import android.view.Surface

public class LuxPlaceholderSurface {
    private val texture = SurfaceTexture(false)

    public val surface: Surface = Surface(texture)

    public fun release() {
        surface.release()
        texture.release()
    }
}
