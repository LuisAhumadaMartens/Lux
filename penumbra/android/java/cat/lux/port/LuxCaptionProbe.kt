package cat.lux.port

import android.content.Context
import android.graphics.Typeface
import android.view.accessibility.CaptioningManager

public class LuxCaptionProbe(context: Context) {
    private val applicationContext = context.applicationContext ?: context
    private val captioning =
        applicationContext.getSystemService(Context.CAPTIONING_SERVICE) as CaptioningManager
    private val lock = Any()
    private var nativeHandle = 0L

    private val listener =
        object : CaptioningManager.CaptioningChangeListener() {
            override fun onEnabledChanged(enabled: Boolean) = notifyChanged()

            override fun onUserStyleChanged(userStyle: CaptioningManager.CaptionStyle) =
                notifyChanged()

            override fun onFontScaleChanged(fontScale: Float) = notifyChanged()
        }

    public fun describeCaptions(): IntArray {
        val style = captioning.userStyle
        var present = 0
        if (style.hasForegroundColor()) present = present or HAS_FOREGROUND
        if (style.hasBackgroundColor()) present = present or HAS_BACKGROUND
        if (style.hasWindowColor()) present = present or HAS_WINDOW
        if (style.hasEdgeType()) present = present or HAS_EDGE
        return intArrayOf(
            if (captioning.isEnabled) 1 else 0,
            captioning.fontScale.toRawBits(),
            present,
            style.foregroundColor,
            style.backgroundColor,
            style.windowColor,
            style.edgeType,
            typefaceCode(style.typeface),
        )
    }

    public fun startObserving(handle: Long) {
        val alreadyObserving =
            synchronized(lock) {
                val observing = nativeHandle != 0L
                nativeHandle = handle
                observing
            }
        if (!alreadyObserving) {
            captioning.addCaptioningChangeListener(listener)
        }
    }

    public fun stopObserving() {
        val wasObserving =
            synchronized(lock) {
                val observing = nativeHandle != 0L
                nativeHandle = 0L
                observing
            }
        if (wasObserving) {
            captioning.removeCaptioningChangeListener(listener)
        }
    }

    private fun notifyChanged() {
        synchronized(lock) {
            if (nativeHandle != 0L) {
                nativeOnCaptionsChanged(nativeHandle)
            }
        }
    }

    private external fun nativeOnCaptionsChanged(handle: Long)

    private fun typefaceCode(typeface: Typeface?): Int {
        if (typeface == null) {
            return 0
        }
        return TYPEFACES.firstOrNull { (family, _) ->
            typeface == Typeface.create(family, Typeface.NORMAL)
        }?.second ?: 0
    }

    private companion object {
        const val HAS_FOREGROUND = 1
        const val HAS_BACKGROUND = 2
        const val HAS_WINDOW = 4
        const val HAS_EDGE = 8

        val TYPEFACES =
            listOf(
                "sans-serif" to 4,
                "sans-serif-condensed" to 4,
                "serif-monospace" to 1,
                "serif" to 2,
                "sans-serif-monospace" to 3,
                "casual" to 5,
                "cursive" to 6,
                "sans-serif-smallcaps" to 7,
            )
    }
}
