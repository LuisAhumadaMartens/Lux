package cat.lux.sample

import android.content.res.AssetManager
import java.net.URI
import org.json.JSONArray

internal data class Preset(val title: String, val url: String)

internal fun readPresets(assets: AssetManager): List<Preset> {
    val catalogue = assets.open("presets.json").bufferedReader().use { JSONArray(it.readText()) }
    val base = URI("https://lux.cat/demo/")
    return List(catalogue.length()) { index ->
        val entry = catalogue.getJSONObject(index)
        Preset(entry.getString("title"), base.resolve(entry.getString("url")).toString())
    }
}
