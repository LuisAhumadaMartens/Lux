package cat.lux.core

import cat.lux.LuxUiGamut
import cat.lux.LuxUiLayout
import cat.lux.LuxUiPresentation
import cat.lux.LuxUiSlot

internal object LuxUiDecoder {
    fun controls(json: Any?): LuxUiControls {
        val section = json.members()
        return LuxUiControls(
            version = section.long("version"),
            items = section.list("items").map { control(it.members()) },
        )
    }

    fun menu(json: Any?): LuxUiMenu {
        val section = json.members()
        return LuxUiMenu(
            version = section.long("version"),
            open = section.flag("open"),
            path = section.list("path").map { (it as Double).toInt() },
            highlighted = section.int("highlighted"),
            root = section["root"]?.let { menuNode(it.members()) },
            plugin = if ("plugin" in section) section.flag("plugin") else false,
        )
    }

    fun seekBar(json: Any?): LuxUiSeekBar {
        val section = json.members()
        val playhead = section.getValue("playhead").members()
        return LuxUiSeekBar(
            version = section.long("version"),
            playhead =
                LuxUiPlayhead(playhead.long("position_us"), playhead.number("rate"), playhead.long("anchor_us")),
            durationUs = section.long("duration_us"),
            durationKnown = section.flag("duration_known"),
            live = section.flag("live"),
            atLiveEdge = section.flag("at_live_edge"),
            window = span(section.getValue("window_us")),
            buffered = section.list("buffered_us").map { span(it) },
            adMarkers = section.list("ad_markers").map { adMarker(it.members()) },
            scrub =
                section["scrub"]?.members()?.let {
                    LuxUiScrub(it.number("fraction"), it.long("position_us"))
                },
            chapters =
                if ("chapters" in section) section.list("chapters").map { chapter(it.members()) } else emptyList(),
            ad = section["ad"]?.let { adPlayback(it.members()) },
        ).also { bar ->
            bar.liveOffsetUs = section["live_offset_us"]?.let { section.long("live_offset_us") }
        }
    }

    fun focus(json: Any?): LuxUiFocus {
        val section = json.members()
        return LuxUiFocus(
            version = section.long("version"),
            target = section["target"] as String?,
            restore = section.text("restore"),
            edges =
                section.list("edges").map {
                    val edge = it.members()
                    LuxUiFocusEdge(
                        id = edge.text("id"),
                        up = edge["up"] as String?,
                        down = edge["down"] as String?,
                        left = edge["left"] as String?,
                        right = edge["right"] as String?,
                    )
                },
        )
    }

    fun announcements(json: Any?): LuxUiAnnouncements {
        val section = json.members()
        return LuxUiAnnouncements(
            version = section.long("version"),
            queue =
                section.list("queue").map {
                    val entry = it.members()
                    LuxUiAnnouncement(
                        sequence = entry.long("sequence"),
                        key = entry.text("key"),
                        args = arguments(entry["args"]),
                        politeness = entry.named("politeness", LuxUiPoliteness.entries) { value -> value.wireName },
                    )
                },
        )
    }

    fun modes(json: Any?): LuxUiModes {
        val section = json.members()
        val rightToLeft = section.flag("rtl")
        val pip = section.getValue("pip").members()
        return LuxUiModes(
            version = section.long("version"),
            phase = section.named("phase", LuxUiPhase.entries) { it.wireName },
            spinner = section.flag("spinner"),
            error = section["error"]?.members()?.let { LuxUiError(it.int("code"), it.flag("retryable")) },
            chromeVisible = section.flag("chrome_visible"),
            ad = ad(section.getValue("ad").members()),
            presentation = presentation(section.text("presentation")),
            pictureInPicture =
                LuxUiPictureInPicture(
                    suspended = pip.flag("suspended"),
                    held = pip.flag("held"),
                    restore = presentation(pip.text("restore")),
                    captionsMirrored = pip.flag("captions_mirrored"),
                ),
            layout = section.named("layout", LuxUiLayout.entries) { it.name.lowercase() },
            rightToLeft = rightToLeft,
            controlBarRightToLeft = section["control_bar_rtl"] as Boolean? ?: rightToLeft,
            videoFit = section.named("video_fit", LuxUiVideoFit.entries) { it.wireName },
            videoFillMode = section.named("video_fill_mode", LuxUiVideoFillMode.entries) { it.wireName },
            videoFillColor = section.text("video_fill_color"),
            warning =
                section["warning"]?.members()?.let {
                    LuxUiWarning(
                        code = it.int("code"),
                        severity = it.named("severity", LuxUiSeverity.entries) { severity -> severity.wireName },
                        retryable = it.flag("retryable"),
                        sequence = it.long("sequence"),
                    )
                },
            pictureAspectRatio =
                section["picture_aspect_ratio"]?.members()?.let {
                    LuxUiAspectRatio(width = it.long("width"), height = it.long("height"))
                },
            notice =
                section["notice"]?.members()?.let {
                    LuxUiNotice(code = it.int("code"), sequence = it.long("sequence"))
                },
        )
    }

    private fun control(control: Map<String, Any?>): LuxUiControl =
        LuxUiControl(
            controlId = control.int("control_id"),
            name = control.text("name"),
            kind = control.named("kind", LuxUiControlKind.entries) { it.wireName },
            role = control.named("role", LuxUiRole.entries) { it.wireName },
            slot = control.named("slot", LuxUiSlot.entries) { it.name.lowercase() },
            visible = control.flag("visible"),
            enabled = control.flag("enabled"),
            focusable = control.flag("focusable"),
            pressed = control["pressed"] as Boolean?,
            expanded = control["expanded"] as Boolean?,
            labelKey = control.text("label_key"),
            iconToken = control.text("icon_token"),
            range =
                if ("value_now" in control) {
                    LuxUiRange(control.number("value_min"), control.number("value_max"), control.number("value_now"))
                } else {
                    null
                },
            valueText =
                control["value_text"]?.members()?.let { LuxUiText(it.text("key"), arguments(it["args"])) },
        )

    private fun menuNode(node: Map<String, Any?>): LuxUiMenuNode =
        LuxUiMenuNode(
            id = node.text("id"),
            labelKey = node.text("label_key"),
            labelArgs = arguments(node["label_args"]),
            kind = node.named("kind", LuxUiMenuNodeKind.entries) { it.wireName },
            selected = node.flag("selected"),
            children = node.list("children").map { menuNode(it.members()) },
            video = node["video"]?.let { menuVideo(it.members()) },
        )

    private fun menuVideo(video: Map<String, Any?>): LuxUiMenuVideo =
        LuxUiMenuVideo(
            width = video.int("width"),
            height = video.int("height"),
            frameRate = video.number("frame_rate"),
            codec = video.text("codec"),
            range = video.text("range"),
            bitrateBitsPerSecond = video.long("bitrate_bps"),
        )

    private fun chapter(chapter: Map<String, Any?>): LuxUiChapter =
        LuxUiChapter(chapter.long("start_us"), chapter.long("end_us"), chapter.text("title"))

    private fun adPlayback(ad: Map<String, Any?>): LuxUiAdPlayback =
        LuxUiAdPlayback(
            positionUs = ad.long("position_us"),
            rate = ad.number("rate"),
            anchorUs = ad.long("anchor_us"),
            durationUs = ad["duration_us"]?.let { ad.long("duration_us") },
        )

    private fun adMarker(marker: Map<String, Any?>): LuxUiAdMarker =
        LuxUiAdMarker(
            startUs = marker.long("start_us"),
            durationUs = marker.long("duration_us"),
            occupies = marker.named("occupies", LuxUiMarkerOccupies.entries) { it.wireName },
            style = marker.named("style", LuxUiMarkerStyle.entries) { it.wireName },
            played = marker.flag("played"),
        )

    fun themeTokens(json: Any?): LuxUiThemeTokens {
        val section = json.members()
        val colors = LinkedHashMap<String, LuxUiThemeColor>()
        val numbers = LinkedHashMap<String, Double>()
        for ((name, entry) in section.getValue("tokens").members()) {
            val token = entry.members()
            when (token.text("type")) {
                "color" -> colors[name] = themeColor(token.getValue("value").members())
                "dimension", "duration", "number", "fontWeight" -> numbers[name] = token.number("value")
            }
        }
        return LuxUiThemeTokens(section.long("version"), colors, numbers)
    }

    private fun themeColor(color: Map<String, Any?>): LuxUiThemeColor =
        LuxUiThemeColor(
            space = gamut(color.text("space")),
            red = color.number("red"),
            green = color.number("green"),
            blue = color.number("blue"),
            alpha = color.number("alpha"),
        )

    private fun gamut(name: String): LuxUiGamut =
        when (name) {
            "srgb" -> LuxUiGamut.Srgb
            "display-p3" -> LuxUiGamut.DisplayP3
            "rec2020" -> LuxUiGamut.Rec2020
            else -> throw IllegalArgumentException("Unknown colour space $name")
        }

    private fun ad(ad: Map<String, Any?>): LuxUiAd =
        LuxUiAd(
            active = ad.flag("active"),
            owner = ad.named("owner", LuxUiAdOwner.entries) { it.wireName },
            skip = ad.named("skip", LuxUiSkip.entries) { it.wireName },
            phase = ad.named("phase", LuxUiAdState.entries) { it.wireName },
            providerOwnsSkip = ad.flag("provider_owns_skip"),
            showCountdown = ad.flag("show_countdown"),
            showPodPosition = ad.flag("show_pod_position"),
            countdownSeconds = ad.int("countdown_seconds"),
            podIndex = ad.int("pod_index"),
            podSize = ad.int("pod_size"),
        )

    private fun presentation(value: String): LuxUiPresentation =
        when (value) {
            "inline" -> LuxUiPresentation.Inline
            "fullscreen" -> LuxUiPresentation.Fullscreen
            "picture_in_picture" -> LuxUiPresentation.PictureInPicture
            else -> throw IllegalArgumentException("Unknown presentation $value")
        }

    private fun span(json: Any?): LuxUiSpan {
        val pair = json as List<*>
        return LuxUiSpan((pair[0] as Double).toLong(), (pair[1] as Double).toLong())
    }

    private fun arguments(json: Any?): Map<String, Any> =
        json?.members()?.mapValues { requireNotNull(it.value) { "Null argument ${it.key}" } } ?: emptyMap()

    private fun Any?.members(): Map<String, Any?> {
        require(this is Map<*, *>) { "Expected a JSON object" }
        @Suppress("UNCHECKED_CAST")
        return this as Map<String, Any?>
    }

    private fun Map<String, Any?>.number(name: String): Double = getValue(name) as Double

    private fun Map<String, Any?>.long(name: String): Long = number(name).toLong()

    private fun Map<String, Any?>.int(name: String): Int = number(name).toInt()

    private fun Map<String, Any?>.flag(name: String): Boolean = getValue(name) as Boolean

    private fun Map<String, Any?>.text(name: String): String = getValue(name) as String

    private fun Map<String, Any?>.list(name: String): List<Any?> = getValue(name) as List<*>

    private fun <T> Map<String, Any?>.named(name: String, values: List<T>, wireName: (T) -> String): T {
        val wanted = text(name)
        return requireNotNull(values.firstOrNull { wireName(it) == wanted }) { "Unknown $name $wanted" }
    }
}
