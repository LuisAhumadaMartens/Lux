package cat.lux.sample

import android.app.AlertDialog
import android.app.UiModeManager
import android.content.ActivityNotFoundException
import android.content.res.Configuration
import android.net.Uri
import android.os.Bundle
import android.text.InputType
import android.util.Log
import android.view.View
import android.widget.Button
import android.widget.EditText
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.contract.ActivityResultContracts
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import cat.lux.LuxTextTrackKind
import cat.lux.LuxTextTrackMode
import cat.lux.LuxUiEffect
import cat.lux.LuxUiLayout
import cat.lux.LuxUiPresentation
import cat.lux.compose.LuxPlayerComposeView
import cat.lux.core.Lux
import cat.lux.core.LuxException
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiEffectListener
import cat.lux.settings.LuxSettings
import java.io.File
import kotlin.concurrent.thread

class MainActivity : ComponentActivity() {
    private lateinit var player: LuxPlayer
    private lateinit var ui: LuxUi
    private lateinit var playerView: LuxPlayerComposeView
    private lateinit var root: LinearLayout
    private lateinit var source: EditText
    private lateinit var toolbar: LinearLayout
    private lateinit var presetsButton: Button
    private lateinit var presets: List<Preset>
    private lateinit var documents: DocumentStore
    private var television = false
    private var mediaCopy: File? = null
    private var resumeAfterPicker = false

    private val mediaPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { document ->
        importDocument(document, ::playFile)
    }

    private val subtitlePicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { document ->
        importDocument(document, ::showSubtitles)
    }

    private val fullscreenBack = object : OnBackPressedCallback(false) {
        override fun handleOnBackPressed() {
            setFullscreen(false)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        television = getSystemService(UiModeManager::class.java)?.currentModeType ==
            Configuration.UI_MODE_TYPE_TELEVISION
        player = LuxPlayer()
        ui = LuxUi(player, if (television) LuxUiLayout.Tv else LuxUiLayout.Mobile)
        presets = readPresets(assets)
        documents = DocumentStore(this).apply { clear() }
        source = EditText(this).apply {
            setSingleLine()
            setHint(R.string.stream_url)
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        }
        presetsButton = button(R.string.presets, ::choosePreset).apply {
            id = R.id.presets_button
            isFocusableInTouchMode = television
        }
        val buttons = LinearLayout(this).apply {
            addView(button(R.string.play_stream) { play(source.text.toString()) }.apply {
                id = R.id.play_stream_button
            })
            addView(presetsButton)
            addView(button(R.string.open_file) { pickDocument(mediaPicker, arrayOf("video/*", "audio/*", "application/ogg")) })
            addView(button(R.string.add_subtitles, ::pickSubtitles))
            addView(button(R.string.settings, ::chooseSetting))
            addView(button(R.string.statistics, ::showStatistics))
        }
        val buttonScroll = HorizontalScrollView(this).apply { addView(buttons) }
        toolbar = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            addView(source)
            addView(buttonScroll)
        }
        playerView = LuxPlayerComposeView(this).apply {
            ui = this@MainActivity.ui
            onSurface = { surface -> if (!player.isClosed) player.setVideoSurface(surface) }
        }

        root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            addView(toolbar)
            isFocusableInTouchMode = true
        }
        if (!television) showPlayer()
        ViewCompat.setOnApplyWindowInsetsListener(root) { view, insets ->
            val padding = insets.getInsets(
                WindowInsetsCompat.Type.systemBars() or WindowInsetsCompat.Type.displayCutout(),
            )
            view.setPadding(padding.left, padding.top, padding.right, padding.bottom)
            insets
        }
        setContentView(root)
        if (television) presetsButton.requestFocus() else root.requestFocus()

        onBackPressedDispatcher.addCallback(this, fullscreenBack)
        ui.listener = LuxUiEffectListener { effect ->
            if (effect.kind == LuxUiEffect.RequestPresentation) {
                setFullscreen(effect.presentation == LuxUiPresentation.Fullscreen)
            }
        }
        ui.reportPresentationAvailable(LuxUiPresentation.Fullscreen, true)
        ui.reportPresentationAvailable(LuxUiPresentation.PictureInPicture, false)
        Log.i("LuxSample", "C API version ${Lux.apiVersion()}")
    }

    override fun onStop() {
        player.pause()
        super.onStop()
    }

    override fun onDestroy() {
        playerView.disposeComposition()
        ui.close()
        player.close()
        super.onDestroy()
    }

    private fun button(label: Int, action: () -> Unit): Button = Button(this).apply {
        setText(label)
        setOnClickListener { action() }
    }

    private fun showPlayer() {
        if (playerView.parent != null) return
        root.addView(playerView, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))
    }

    private fun setFullscreen(fullscreen: Boolean) {
        if (fullscreen) showPlayer()
        toolbar.visibility = if (fullscreen) View.GONE else View.VISIBLE
        if (television) {
            if (fullscreen) playerView.requestFocus() else presetsButton.requestFocus()
        }
        fullscreenBack.isEnabled = fullscreen
        val bars = WindowInsetsCompat.Type.systemBars()
        WindowCompat.getInsetsController(window, playerView).apply {
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            if (fullscreen) hide(bars) else show(bars)
        }
        ui.notifyPresentation(if (fullscreen) LuxUiPresentation.Fullscreen else LuxUiPresentation.Inline)
    }

    private fun choosePreset() {
        AlertDialog.Builder(this)
            .setTitle(R.string.presets)
            .setItems(presets.map(Preset::title).toTypedArray()) { _, index ->
                val address = presets[index].url
                source.setText(address)
                play(address)
            }
            .show()
    }

    private fun play(address: String) {
        val url = Uri.parse(address.trim())
        if (url.scheme?.lowercase() !in setOf("http", "https") || url.host.isNullOrEmpty()) {
            showMessage(R.string.invalid_stream_url)
            return
        }
        load(url)
    }

    private fun load(address: Uri) {
        if (television) setFullscreen(true)
        player.source = address.toString()
        player.play()
    }

    private fun pickSubtitles() {
        if (player.source.isEmpty()) {
            showMessage(R.string.subtitles_need_media)
            return
        }
        pickDocument(subtitlePicker, arrayOf("*/*"))
    }

    private fun pickDocument(picker: ActivityResultLauncher<Array<String>>, types: Array<String>) {
        resumeAfterPicker = !player.paused
        try {
            picker.launch(types)
        } catch (_: ActivityNotFoundException) {
            showMessage(R.string.no_file_picker)
        }
    }

    private fun importDocument(document: Uri?, open: (File) -> Unit) {
        val resume = resumeAfterPicker
        if (document == null) {
            if (resume) player.play()
            return
        }
        thread {
            val copy = documents.copy(document)
            runOnUiThread {
                if (isDestroyed) return@runOnUiThread
                copy.onSuccess(open).onFailure { error ->
                    Log.w("LuxSample", "Could not copy the document", error)
                    showMessage(R.string.document_failed)
                    if (resume) player.play()
                }
            }
        }
    }

    private fun playFile(file: File) {
        val previous = mediaCopy
        mediaCopy = file
        load(Uri.fromFile(file))
        previous?.let(documents::discard)
    }

    private fun showSubtitles(file: File) {
        try {
            val added = player.addTextTrackFromUrl(
                LuxTextTrackKind.Subtitles,
                Uri.fromFile(file).toString(),
                file.name,
            )
            player.textTracks
                .filter { it.index != added && it.mode == LuxTextTrackMode.Showing }
                .forEach { player.setTextTrackMode(it.index, LuxTextTrackMode.Disabled) }
            player.setTextTrackMode(added, LuxTextTrackMode.Showing)
        } catch (error: LuxException) {
            Log.w("LuxSample", "Could not add the subtitles", error)
            showMessage(R.string.document_failed)
        }
        if (resumeAfterPicker) player.play()
    }

    private fun showMessage(message: Int) {
        Toast.makeText(this, message, Toast.LENGTH_LONG).show()
    }

    private fun chooseSetting() {
        val names = LuxSettings.all.map { it.name }.sorted()
        AlertDialog.Builder(this)
            .setTitle(R.string.settings)
            .setItems(names.toTypedArray()) { _, index -> editSetting(names[index]) }
            .show()
    }

    private fun editSetting(name: String) {
        val editor = EditText(this).apply {
            setSingleLine()
            setText(player.getSetting(name))
        }
        AlertDialog.Builder(this)
            .setTitle(name)
            .setView(editor)
            .setNegativeButton(android.R.string.cancel, null)
            .setNeutralButton(R.string.reset_setting) { _, _ -> player.resetUserSetting(name) }
            .setPositiveButton(android.R.string.ok, null)
            .create()
            .apply {
                setOnShowListener {
                    getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener {
                        try {
                            player.setSetting(name, editor.text.toString())
                            dismiss()
                        } catch (error: LuxException) {
                            editor.error = error.message ?: getString(R.string.invalid_setting)
                        }
                    }
                }
            }
            .show()
    }

    private fun showStatistics() {
        val stats = player.statistics
        val unavailable = getString(R.string.unavailable)
        AlertDialog.Builder(this)
            .setTitle(R.string.statistics)
            .setMessage(getString(
                R.string.statistics_snapshot,
                stats.averagePlaybackBitrateKbps?.toLong()?.toString() ?: unavailable,
                stats.droppedFrames?.toString() ?: unavailable,
                stats.renditionSwitchCount?.toString() ?: unavailable,
            ))
            .setPositiveButton(android.R.string.ok, null)
            .show()
    }
}
