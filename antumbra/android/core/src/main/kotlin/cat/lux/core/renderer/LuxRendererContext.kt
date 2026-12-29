package cat.lux.core.renderer

import cat.lux.LuxUiMotion
import cat.lux.core.LuxUi

@RequiresOptIn(message = "This integration is reserved for Lux renderers.")
public annotation class LuxRendererContext

@LuxRendererContext
@JvmSynthetic
public fun LuxUi.reportMotion(renderer: Any, motion: LuxUiMotion?) {
    reportRendererMotion(renderer, motion)
}
