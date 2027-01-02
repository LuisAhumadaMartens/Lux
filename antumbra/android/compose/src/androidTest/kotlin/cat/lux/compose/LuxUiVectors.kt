package cat.lux.compose

import androidx.compose.runtime.mutableStateOf
import androidx.test.platform.app.InstrumentationRegistry
import cat.lux.LuxUiLayout
import cat.lux.core.LuxUiAnnouncements
import cat.lux.core.LuxUiControls
import cat.lux.core.LuxUiFocus
import cat.lux.core.LuxUiMenu
import cat.lux.core.LuxUiModes
import cat.lux.core.LuxUiSeekBar

internal data class LuxUiVector(
    val name: String,
    val controls: LuxUiControls,
    val menu: LuxUiMenu,
    val seekBar: LuxUiSeekBar,
    val focus: LuxUiFocus,
    val announcements: LuxUiAnnouncements,
    val modes: LuxUiModes,
) {
    fun inLayout(layout: LuxUiLayout): LuxUiVector = copy(modes = modes.copy(layout = layout))

    fun state(): LuxChromeState =
        LuxChromeState(
            controls = mutableStateOf(controls),
            menu = mutableStateOf(menu),
            seekBar = mutableStateOf(seekBar),
            focus = mutableStateOf(focus),
            announcements = mutableStateOf(announcements),
            modes = mutableStateOf(modes),
            nowUs = { seekBar.playhead.anchorUs },
            send = { _, _, _ -> },
            dispatchKey = { false },
        )
}

internal object LuxUiVectors {
    private const val MINIMUM_VECTORS = 30
    private const val DIRECTORY = "ui-vectors"

    fun load(): List<LuxUiVector> {
        val assets = InstrumentationRegistry.getInstrumentation().context.assets
        val names = assets.list(DIRECTORY).orEmpty().filter { it.endsWith(".json") }.sorted()
        check(names.size >= MINIMUM_VECTORS) { "only ${names.size} shared UI vectors are packaged" }
        return names.map { name -> decode(name, assets.open("$DIRECTORY/$name").bufferedReader().use { it.readText() }) }
    }

    private fun decode(name: String, text: String): LuxUiVector {
        val parser = Class.forName("cat.lux.core.LuxUiJson").getField("Companion").get(null)
        val document = parser.javaClass.getMethod("parse", String::class.java).invoke(parser, text) as Map<*, *>
        val model = document["view_model"] as Map<*, *>
        val decoderType = Class.forName("cat.lux.core.LuxUiDecoder")
        val decoder = decoderType.getField("INSTANCE").get(null)

        fun section(method: String, member: String): Any? =
            decoderType.getMethod(method, Any::class.java).invoke(decoder, model[member])

        return LuxUiVector(
            name = name.removeSuffix(".json"),
            controls = section("controls", "controls") as LuxUiControls,
            menu = section("menu", "menu") as LuxUiMenu,
            seekBar = section("seekBar", "seek_bar") as LuxUiSeekBar,
            focus = section("focus", "focus") as LuxUiFocus,
            announcements = section("announcements", "announcements") as LuxUiAnnouncements,
            modes = section("modes", "modes") as LuxUiModes,
        )
    }
}
