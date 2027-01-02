package cat.lux.ima

import android.graphics.Rect
import android.os.Bundle
import android.view.Surface
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import androidx.activity.ComponentActivity
import cat.lux.LuxUiPresentation
import cat.lux.compose.LuxPlayerComposeView
import cat.lux.core.LuxUi

class ImaFullscreenTestActivity : ComponentActivity() {
    private lateinit var root: FrameLayout
    lateinit var viewport: FrameLayout
        private set
    lateinit var adContainer: FrameLayout
        private set
    private lateinit var chrome: LuxPlayerComposeView

    var surface: Surface? = null
        private set

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        root = FrameLayout(this)
        viewport = FrameLayout(this)
        chrome = LuxPlayerComposeView(this)
        adContainer = FrameLayout(this)
        viewport.addView(chrome, fillViewport())
        viewport.addView(adContainer, fillViewport())
        root.addView(viewport, fillViewport())
        setContentView(root)
    }

    fun bind(ui: LuxUi, onSurface: (Surface?) -> Unit) {
        chrome.onSurface = {
            surface = it
            onSurface(it)
        }
        chrome.ui = ui
        ui.reportPresentationAvailable(LuxUiPresentation.Fullscreen, true)
        setFullscreen(false)
    }

    fun setFullscreen(fullscreen: Boolean) {
        if (fullscreen) {
            window.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN)
        } else {
            window.clearFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN)
        }
        viewport.layoutParams = fillViewport().apply {
            topMargin = if (fullscreen) 0 else (48 * resources.displayMetrics.density).toInt()
        }
        chrome.ui?.notifyPresentation(if (fullscreen) LuxUiPresentation.Fullscreen else LuxUiPresentation.Inline)
    }

    fun layoutMatches(fullscreen: Boolean): Boolean {
        val height = root.height - (viewport.layoutParams as FrameLayout.LayoutParams).topMargin
        return viewport.height > 0 && viewport.height == height &&
            (height == root.height) == fullscreen && viewport.width == root.width &&
            adContainer.parent === viewport && adContainer.isAttachedToWindow && adContainer.isShown &&
            adContainer.width == viewport.width && adContainer.height == viewport.height
    }

    fun viewportBounds(): Rect {
        val origin = IntArray(2)
        viewport.getLocationOnScreen(origin)
        return Rect(origin[0], origin[1], origin[0] + viewport.width, origin[1] + viewport.height)
    }

    fun coverAds(onInput: () -> Unit): View =
        View(this).apply {
            isFocusable = true
            setOnClickListener { onInput() }
            viewport.addView(this, fillViewport())
        }

    private fun fillViewport() =
        FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
}
