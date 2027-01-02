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
import cat.lux.LuxEventType
import cat.lux.LuxTextTrackKind
import cat.lux.LuxTextTrackMode
import cat.lux.LuxUiEffect
import cat.lux.LuxUiLayout
import cat.lux.LuxUiPresentation
import cat.lux.compose.LuxPlayerComposeView
import cat.lux.core.Lux
import cat.lux.core.LuxException
import cat.lux.core.LuxPlayer
import cat.lux.core.LuxPlayerListener
import cat.lux.core.LuxQueueEntry
import cat.lux.core.LuxUi
import cat.lux.core.LuxUiEffectListener
import cat.lux.settings.LuxSettings
import java.io.File
import kotlin.concurrent.thread

private const val PENDING_MEDIA_PICK = "pending_media_pick"

class MainActivity : ComponentActivity() {
    internal lateinit var player: LuxPlayer
        private set
    private lateinit var ui: LuxUi
    private lateinit var playerView: LuxPlayerComposeView
    private lateinit var root: LinearLayout
    private lateinit var source: EditText
    private lateinit var toolbar: LinearLayout
    private lateinit var presetsButton: Button
    private lateinit var presets: List<Preset>
    private lateinit var documents: DocumentStore
    private var television = false
    private var sourceGeneration = 0L
    private val subtitleCopies = mutableMapOf<String, File>()
    private val imports = mutableMapOf<DocumentKind, PickerRequest>()
    private var activePicker: PickerRequest? = null

    private enum class DocumentKind { Media, Subtitle }

    private class PickerRequest(
        val kind: DocumentKind,
        val resume: Boolean,
        val source: String,
        val sourceGeneration: Long,
    )

    private val mediaPicker = registerForActivityResult(ActivityResultContracts.OpenDocument(), ::importPickedMedia)

    private val subtitlePicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { document ->
        importDocument(DocumentKind.Subtitle, document)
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
        documents = DocumentStore(this)
        if (savedInstanceState?.getBoolean(PENDING_MEDIA_PICK) == true) {
            val request = PickerRequest(
                DocumentKind.Media,
                resume = false,
                source = player.source,
                sourceGeneration = sourceGeneration,
            )
            activePicker = request
            imports[DocumentKind.Media] = request
        }
        player.listener = LuxPlayerListener { entry ->
            if (entry !is LuxQueueEntry.Event || entry.event.type != LuxEventType.TextTrackRemove) return@LuxPlayerListener
            val remaining = player.tracks.value.text.map { it.id }.toSet()
            val removed = subtitleCopies.keys - remaining
            removed.forEach { id -> subtitleCopies.remove(id)?.let(documents::discard) }
        }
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
            addView(button(R.string.open_file, ::pickMedia).apply { id = R.id.open_file_button })
            addView(button(R.string.add_subtitles, ::pickSubtitles).apply { id = R.id.add_subtitles_button })
            addView(button(R.string.settings, ::chooseSetting).apply { id = R.id.settings_button })
            addView(button(R.string.statistics, ::showStatistics).apply { id = R.id.statistics_button })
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

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        val request = activePicker
        if (request != null && request === imports[DocumentKind.Media]) {
            outState.putBoolean(PENDING_MEDIA_PICK, true)
        }
    }

    override fun onDestroy() {
        imports.clear()
        activePicker = null
        playerView.disposeComposition()
        ui.close()
        player.close()
        documents.close()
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
        imports.clear()
        sourceGeneration++
        player.textTracks.filter { it.id in subtitleCopies && it.mode == LuxTextTrackMode.Showing }
            .forEach { player.setTextTrackMode(it.index, LuxTextTrackMode.Disabled) }
        if (television) setFullscreen(true)
        player.source = address.toString()
        player.play()
    }

    private fun pickMedia() {
        pickDocument(DocumentKind.Media, mediaPicker, arrayOf("video/*", "audio/*", "application/ogg"))
    }

    internal fun importPickedMedia(document: Uri?) {
        importDocument(DocumentKind.Media, document)
    }

    private fun pickSubtitles() {
        if (player.source.isEmpty()) {
            showMessage(R.string.subtitles_need_media)
            return
        }
        pickDocument(DocumentKind.Subtitle, subtitlePicker, arrayOf("*/*"))
    }

    private fun pickDocument(
        kind: DocumentKind,
        picker: ActivityResultLauncher<Array<String>>,
        types: Array<String>,
    ) {
        if (activePicker != null) return
        val request = PickerRequest(kind, !player.paused, player.source, sourceGeneration)
        activePicker = request
        val previous = imports.put(kind, request)
        try {
            picker.launch(types)
        } catch (_: ActivityNotFoundException) {
            activePicker = null
            if (previous == null) imports.remove(kind) else imports[kind] = previous
            showMessage(R.string.no_file_picker)
        }
    }

    private fun importDocument(kind: DocumentKind, document: Uri?) {
        val request = activePicker?.takeIf { it.kind == kind } ?: return
        activePicker = null
        if (imports[kind] !== request) return
        if (!isSourceCurrent(request)) {
            imports.remove(kind)
            return
        }
        if (request.resume) player.play()
        if (document == null) {
            imports.remove(kind)
            return
        }
        thread {
            val copy = documents.copy(document)
            runOnUiThread {
                if (imports[kind] !== request || !isSourceCurrent(request)) {
                    if (imports[kind] === request) imports.remove(kind)
                    copy.getOrNull()?.let(documents::discard)
                    return@runOnUiThread
                }
                imports.remove(kind)
                copy.onSuccess { file ->
                    when (kind) {
                        DocumentKind.Media -> load(Uri.fromFile(file))
                        DocumentKind.Subtitle -> showSubtitles(file)
                    }
                }.onFailure { error ->
                    Log.w("LuxSample", "Could not copy the document", error)
                    showMessage(R.string.document_failed)
                }
            }
        }
    }

    private fun isSourceCurrent(request: PickerRequest): Boolean =
        request.sourceGeneration == sourceGeneration && request.source == player.source

    private fun showSubtitles(file: File) {
        val index = try {
            player.addTextTrackFromUrl(
                LuxTextTrackKind.Subtitles,
                Uri.fromFile(file).toString(),
                file.name,
            )
        } catch (error: LuxException) {
            documents.discard(file)
            Log.w("LuxSample", "Could not add the subtitles", error)
            showMessage(R.string.document_failed)
            return
        }
        val tracks = player.textTracks
        val added = tracks.getOrNull(index)
        if (added == null) {
            documents.discard(file)
            showMessage(R.string.document_failed)
            return
        }
        subtitleCopies[added.id] = file
        try {
            player.setTextTrackMode(index, LuxTextTrackMode.Showing)
            tracks.filter { it.index != index && it.mode == LuxTextTrackMode.Showing }
                .forEach { player.setTextTrackMode(it.index, LuxTextTrackMode.Disabled) }
        } catch (error: LuxException) {
            Log.w("LuxSample", "Could not select the subtitles", error)
            showMessage(R.string.document_failed)
        }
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
