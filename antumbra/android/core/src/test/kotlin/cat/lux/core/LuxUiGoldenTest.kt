package cat.lux.core

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class LuxUiGoldenTest {
    private val vectors: List<File> =
        requireNotNull(File(requireNotNull(System.getProperty("lux.ui.golden"))).listFiles())
            .filter { it.extension == "json" }
            .sortedBy { it.name }

    @Test
    fun everySharedVectorDecodesWithoutLosingAMember() {
        assertTrue(vectors.size >= MINIMUM_VECTORS)
        vectors.forEach { vector ->
            val model = members(members(LuxUiJson.parse(vector.readText()))["view_model"])
            assertEquals(vector.name, model["controls"], wire(LuxUiDecoder.controls(model["controls"])))
            assertEquals(vector.name, model["menu"], wire(LuxUiDecoder.menu(model["menu"])))
            assertEquals(vector.name, model["seek_bar"], wire(LuxUiDecoder.seekBar(model["seek_bar"])))
            assertEquals(vector.name, model["focus"], wire(LuxUiDecoder.focus(model["focus"])))
            assertEquals(
                vector.name,
                model["announcements"],
                wire(LuxUiDecoder.announcements(model["announcements"])),
            )
            assertEquals(vector.name, model["modes"], wire(LuxUiDecoder.modes(model["modes"])))
        }
    }

    @Test
    fun theWarningVectorCarriesTheNoticeAndTheOthersCarryNone() {
        vectors.forEach { vector ->
            val model = members(members(LuxUiJson.parse(vector.readText()))["view_model"])
            assertTrue(vector.name, members(model["modes"]).containsKey("warning"))
            val expected =
                if (vector.name == "warning.json") {
                    LuxUiWarning(code = 3001, severity = LuxUiSeverity.Degraded, retryable = false, sequence = 1)
                } else {
                    null
                }
            assertEquals(vector.name, expected, LuxUiDecoder.modes(model["modes"]).warning)
        }
    }

    @Test
    fun thePortraitVectorCarriesItsRatioAndTheOthersCarryNone() {
        vectors.forEach { vector ->
            val model = members(members(LuxUiJson.parse(vector.readText()))["view_model"])
            assertTrue(vector.name, members(model["modes"]).containsKey("picture_aspect_ratio"))
            val expected = if (vector.name == "portrait_picture.json") LuxUiAspectRatio(9, 16) else null
            assertEquals(vector.name, expected, LuxUiDecoder.modes(model["modes"]).pictureAspectRatio)
        }
    }

    @Test
    fun theSeekBarCarriesChaptersAndTheAdClock() {
        val vector = vectors.single { it.name == "playing.json" }
        val model = members(members(LuxUiJson.parse(vector.readText()))["view_model"])
        val chapter = mapOf("start_us" to 0.0, "end_us" to 5.0, "title" to "Opening")
        val ad = mapOf("position_us" to 1.0, "rate" to 1.0, "anchor_us" to 2.0, "duration_us" to 9.0)
        val section = members(model["seek_bar"]) + mapOf("chapters" to listOf(chapter), "ad" to ad)

        val decoded = LuxUiDecoder.seekBar(section)

        assertEquals(listOf(LuxUiChapter(0, 5, "Opening")), decoded.chapters)
        assertEquals(LuxUiAdPlayback(1, 1.0, 2, 9), decoded.ad)
        assertEquals(section, wire(decoded))
        assertEquals(decoded.chapters, decoded.copy(version = 2).chapters)
        assertEquals(decoded.ad, decoded.copy(version = 2).ad)
    }

    @Test
    fun theParserReadsEscapesAndRejectsDamagedText() {
        assertEquals(
            listOf("a\"b\\c\nd\u0001é", -1.5, 2000.0, true, false, null),
            LuxUiJson.parse("""["a\"b\\c\nd\u0001é", -1.5, 2e3, true, false, null]"""),
        )
        listOf("", "{", "[1,]", "{\"a\" 1}", "\"open", "[1] 2", "nul", "\"\\x\"", "[".repeat(100)).forEach {
            assertThrows(it, IllegalArgumentException::class.java) { LuxUiJson.parse(it) }
        }
    }

    private fun members(json: Any?): Map<*, *> = json as Map<*, *>

    private fun wire(section: LuxUiControls): Map<String, Any?> =
        mapOf("version" to section.version.toDouble(), "items" to section.items.map { wire(it) })

    private fun wire(control: LuxUiControl): Map<String, Any?> {
        val wire =
            mutableMapOf<String, Any?>(
                "control_id" to control.controlId.toDouble(),
                "name" to control.name,
                "kind" to control.kind.wireName,
                "role" to control.role.wireName,
                "slot" to control.slot.name.lowercase(),
                "visible" to control.visible,
                "enabled" to control.enabled,
                "focusable" to control.focusable,
                "pressed" to control.pressed,
                "expanded" to control.expanded,
                "label_key" to control.labelKey,
                "icon_token" to control.iconToken,
            )
        control.range?.let {
            wire["value_min"] = it.minimum
            wire["value_max"] = it.maximum
            wire["value_now"] = it.now
        }
        control.valueText?.let { wire["value_text"] = mapOf("key" to it.key, "args" to it.args) }
        return wire
    }

    private fun wire(section: LuxUiMenu): Map<String, Any?> =
        buildMap {
            put("version", section.version.toDouble())
            put("open", section.open)
            put("path", section.path.map { it.toDouble() })
            put("highlighted", section.highlighted.toDouble())
            put("root", section.root?.let { wire(it) })
            if (section.plugin) {
                put("plugin", true)
            }
        }

    private fun wire(node: LuxUiMenuNode): Map<String, Any?> {
        val wire =
            mutableMapOf<String, Any?>(
                "id" to node.id,
                "label_key" to node.labelKey,
                "kind" to node.kind.wireName,
                "selected" to node.selected,
                "children" to node.children.map { wire(it) },
            )
        if (node.labelArgs.isNotEmpty()) {
            wire["label_args"] = node.labelArgs
        }
        return wire
    }

    private fun wire(section: LuxUiSeekBar): Map<String, Any?> =
        mutableMapOf(
            "version" to section.version.toDouble(),
            "playhead" to
                mapOf(
                    "position_us" to section.playhead.positionUs.toDouble(),
                    "rate" to section.playhead.rate,
                    "anchor_us" to section.playhead.anchorUs.toDouble(),
                ),
            "duration_us" to section.durationUs.toDouble(),
            "duration_known" to section.durationKnown,
            "live" to section.live,
            "at_live_edge" to section.atLiveEdge,
            "window_us" to wire(section.window),
            "buffered_us" to section.buffered.map { wire(it) },
            "ad_markers" to
                section.adMarkers.map {
                    mapOf(
                        "start_us" to it.startUs.toDouble(),
                        "duration_us" to it.durationUs.toDouble(),
                        "occupies" to it.occupies.wireName,
                        "style" to it.style.wireName,
                        "played" to it.played,
                    )
                },
            "scrub" to
                section.scrub?.let {
                    mapOf("fraction" to it.fraction, "position_us" to it.positionUs.toDouble())
                },
        ).apply {
            section.liveOffsetUs?.let { put("live_offset_us", it.toDouble()) }
            if (section.chapters.isNotEmpty()) {
                put("chapters", section.chapters.map { wire(it) })
            }
            section.ad?.let { put("ad", wire(it)) }
        }

    private fun wire(chapter: LuxUiChapter): Map<String, Any?> =
        mapOf(
            "start_us" to chapter.startUs.toDouble(),
            "end_us" to chapter.endUs.toDouble(),
            "title" to chapter.title,
        )

    private fun wire(ad: LuxUiAdPlayback): Map<String, Any?> =
        mapOf(
            "position_us" to ad.positionUs.toDouble(),
            "rate" to ad.rate,
            "anchor_us" to ad.anchorUs.toDouble(),
            "duration_us" to ad.durationUs?.toDouble(),
        )

    private fun wire(span: LuxUiSpan): List<Double> = listOf(span.startUs.toDouble(), span.endUs.toDouble())

    private fun wire(section: LuxUiFocus): Map<String, Any?> =
        mapOf(
            "version" to section.version.toDouble(),
            "target" to section.target,
            "restore" to section.restore,
            "edges" to
                section.edges.map {
                    mapOf("id" to it.id, "up" to it.up, "down" to it.down, "left" to it.left, "right" to it.right)
                },
        )

    private fun wire(section: LuxUiAnnouncements): Map<String, Any?> =
        mapOf(
            "version" to section.version.toDouble(),
            "queue" to
                section.queue.map {
                    mapOf(
                        "sequence" to it.sequence.toDouble(),
                        "key" to it.key,
                        "args" to it.args,
                        "politeness" to it.politeness.wireName,
                    )
                },
        )

    private fun wire(section: LuxUiModes): Map<String, Any?> =
        mapOf(
            "version" to section.version.toDouble(),
            "phase" to section.phase.wireName,
            "spinner" to section.spinner,
            "error" to
                section.error?.let {
                    mapOf("code" to it.code.toDouble(), "retryable" to it.retryable)
                },
            "warning" to
                section.warning?.let {
                    mapOf(
                        "code" to it.code.toDouble(),
                        "severity" to it.severity.wireName,
                        "retryable" to it.retryable,
                        "sequence" to it.sequence.toDouble(),
                    )
                },
            "notice" to
                section.notice?.let {
                    mapOf("code" to it.code.toDouble(), "sequence" to it.sequence.toDouble())
                },
            "chrome_visible" to section.chromeVisible,
            "ad" to wire(section.ad),
            "presentation" to wireName(section.presentation.name),
            "pip" to
                mapOf(
                    "suspended" to section.pictureInPicture.suspended,
                    "held" to section.pictureInPicture.held,
                    "restore" to wireName(section.pictureInPicture.restore.name),
                    "captions_mirrored" to section.pictureInPicture.captionsMirrored,
                ),
            "layout" to section.layout.name.lowercase(),
            "rtl" to section.rightToLeft,
            "control_bar_rtl" to section.controlBarRightToLeft,
            "video_fit" to section.videoFit.wireName,
            "video_fill_mode" to section.videoFillMode.wireName,
            "video_fill_color" to section.videoFillColor,
            "picture_aspect_ratio" to
                section.pictureAspectRatio?.let {
                    mapOf("width" to it.width.toDouble(), "height" to it.height.toDouble())
                },
        )

    private fun wire(ad: LuxUiAd): Map<String, Any?> =
        mapOf(
            "active" to ad.active,
            "owner" to ad.owner.wireName,
            "skip" to ad.skip.wireName,
            "phase" to ad.phase.wireName,
            "provider_owns_skip" to ad.providerOwnsSkip,
            "show_countdown" to ad.showCountdown,
            "show_pod_position" to ad.showPodPosition,
            "countdown_seconds" to ad.countdownSeconds.toDouble(),
            "pod_index" to ad.podIndex.toDouble(),
            "pod_size" to ad.podSize.toDouble(),
        )

    private fun wireName(name: String): String = name.replace(Regex("(?<=.)(?=[A-Z])"), "_").lowercase()

    private companion object {
        private const val MINIMUM_VECTORS = 37
    }
}
