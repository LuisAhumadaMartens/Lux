package cat.lux.compose

import android.content.Context
import android.graphics.Canvas
import android.util.AttributeSet
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.widget.FrameLayout
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.AbstractComposeView
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.viewinterop.AndroidView
import cat.lux.LuxUiPresentation
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiAspectRatio
import cat.lux.core.LuxUiVideoFit
import cat.lux.designtokens.Tokens

@Composable
public fun LuxPlayerView(
    ui: LuxUi,
    modifier: Modifier = Modifier,
    tokens: Tokens? = null,
    onSurface: ((Surface?) -> Unit)? = null,
) {
    PlayerViewContent(ui, modifier, tokens, null, onSurface, null)
}

@Composable
public fun LuxPlayerView(
    ui: LuxUi,
    title: String?,
    modifier: Modifier = Modifier,
    tokens: Tokens? = null,
    onSurface: ((Surface?) -> Unit)? = null,
) {
    PlayerViewContent(ui, modifier, tokens, title, onSurface, null)
}

@Composable
public fun LuxPlayerView(
    ui: LuxUi,
    captions: @Composable BoxScope.(LuxCaptionLayoutState) -> Unit,
    modifier: Modifier = Modifier,
    tokens: Tokens? = null,
    onSurface: ((Surface?) -> Unit)? = null,
) {
    PlayerViewContent(ui, modifier, tokens, null, onSurface, captions)
}

@Composable
public fun LuxPlayerView(
    ui: LuxUi,
    captions: @Composable BoxScope.(LuxCaptionLayoutState) -> Unit,
    title: String?,
    modifier: Modifier = Modifier,
    tokens: Tokens? = null,
    onSurface: ((Surface?) -> Unit)? = null,
) {
    PlayerViewContent(ui, modifier, tokens, title, onSurface, captions)
}

@Composable
private fun PlayerViewContent(
    ui: LuxUi,
    modifier: Modifier,
    tokens: Tokens?,
    title: String?,
    onSurface: ((Surface?) -> Unit)?,
    captions: (@Composable BoxScope.(LuxCaptionLayoutState) -> Unit)?,
) {
    val state = rememberLuxChromeState(ui)
    LuxPictureInPictureReport(ui)
    PlayerViewContent(state, modifier, tokens, title, onSurface, captions)
}

@Composable
internal fun PlayerViewContent(
    state: LuxChromeState,
    modifier: Modifier,
    tokens: Tokens?,
    title: String?,
    onSurface: ((Surface?) -> Unit)?,
    captions: (@Composable BoxScope.(LuxCaptionLayoutState) -> Unit)?,
) {
    Box(modifier = modifier) {
        if (onSurface != null) {
            key(state) {
                val listener by rememberUpdatedState(onSurface)
                val modes = state.modes.value
                AndroidView(
                    factory = { context -> FittedVideoSurface(context) { listener(it) } },
                    modifier = Modifier.matchParentSize(),
                    update = { it.setFit(modes.pictureAspectRatio, modes.videoFit) },
                )
            }
        }
        if (captions == null) {
            LuxPlayerChrome(state, title, Modifier.fillMaxSize(), tokens)
        } else {
            val layout = remember(state) { LuxCaptionLayoutState() }
            val modes = state.modes.value
            val pictureInPicture = modes.pictureInPicture
            val suspended = pictureInPicture.suspended || modes.presentation == LuxUiPresentation.PictureInPicture
            if (!suspended || pictureInPicture.captionsMirrored) {
                captions(layout)
            }
            LuxPlayerChrome(state, layout, title, Modifier.fillMaxSize(), tokens)
        }
    }
}

@Composable
public fun LuxVideoSurface(
    onSurface: (Surface?) -> Unit,
    modifier: Modifier = Modifier,
) {
    val listener by rememberUpdatedState(onSurface)
    AndroidView(
        factory = { context -> createVideoSurface(context) { listener(it) } },
        modifier = modifier,
    )
}

private fun createVideoSurface(context: Context, onSurface: (Surface?) -> Unit): SurfaceView =
    SurfaceView(context).apply {
        holder.addCallback(
            object : SurfaceHolder.Callback {
                override fun surfaceCreated(holder: SurfaceHolder) {
                    onSurface(holder.surface)
                }

                override fun surfaceChanged(
                    holder: SurfaceHolder,
                    format: Int,
                    width: Int,
                    height: Int,
                ) = Unit

                override fun surfaceDestroyed(holder: SurfaceHolder) {
                    onSurface(null)
                }
            },
        )
    }

private class FittedVideoSurface(context: Context, onSurface: (Surface?) -> Unit) : FrameLayout(context) {
    private val surface = createVideoSurface(context, onSurface)
    private var ratio: LuxUiAspectRatio? = null
    private var fit = LuxUiVideoFit.Stretch

    init {
        addView(surface)
    }

    fun setFit(ratio: LuxUiAspectRatio?, fit: LuxUiVideoFit) {
        if (this.ratio == ratio && this.fit == fit) return
        this.ratio = ratio
        this.fit = fit
        requestLayout()
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        val box = IntSize(MeasureSpec.getSize(widthMeasureSpec), MeasureSpec.getSize(heightMeasureSpec))
        val size = fittedVideoSize(box, ratio, fit)
        surface.measure(
            MeasureSpec.makeMeasureSpec(size.width, MeasureSpec.EXACTLY),
            MeasureSpec.makeMeasureSpec(size.height, MeasureSpec.EXACTLY),
        )
        setMeasuredDimension(box.width, box.height)
    }

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        val x = (width - surface.measuredWidth) / 2
        val y = (height - surface.measuredHeight) / 2
        surface.layout(x, y, x + surface.measuredWidth, y + surface.measuredHeight)
    }

    override fun dispatchDraw(canvas: Canvas) {
        val saved = canvas.save()
        canvas.clipRect(0, 0, width, height)
        super.dispatchDraw(canvas)
        canvas.restoreToCount(saved)
    }
}

public class LuxPlayerComposeView
    @JvmOverloads
    constructor(
        context: Context,
        attributes: AttributeSet? = null,
    ) : AbstractComposeView(context, attributes) {
        public var ui: LuxUi? by mutableStateOf(null)

        public var tokens: Tokens? by mutableStateOf(null)

        public var title: String? by mutableStateOf(null)

        public var onSurface: ((Surface?) -> Unit)? by mutableStateOf(null)

        @Composable
        override fun Content() {
            ui?.let { LuxPlayerView(it, tokens = tokens, title = title, onSurface = onSurface) }
        }
    }
