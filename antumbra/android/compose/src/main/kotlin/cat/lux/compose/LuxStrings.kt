package cat.lux.compose

import android.content.res.Resources
import android.icu.text.MessageFormat
import cat.lux.core.LuxUiText
import java.util.Locale

internal class LuxStrings(private val resources: Resources) {
    private val locale: Locale =
        resources.configuration.locales
            .getFirstMatch(arrayOf("en", "es", "ca", "ru"))
            ?.takeIf { it.language in setOf("es", "ca", "ru") } ?: Locale.ENGLISH

    private val drawables: Map<String, Int> = readDrawables()

    fun has(key: String): Boolean = key in IDS

    fun text(key: String, args: Map<String, Any> = emptyMap()): String {
        val id = IDS[key] ?: return key
        val pattern = resources.getString(id)
        val prepared =
            args.mapValues { (name, value) ->
                if (value is Number && !pattern.contains("{$name, plural")) whole(value) else value
            }
        return MessageFormat(pattern, locale).format(prepared as Any)
    }

    fun text(message: LuxUiText): String = text(message.key, message.args)

    fun icon(token: String): Int? = drawables[token]

    private fun whole(value: Number): String {
        val number = value.toDouble()
        return if (number == Math.rint(number)) number.toLong().toString() else number.toString()
    }

    private fun readDrawables(): Map<String, Int> {
        val tokens = resources.getStringArray(R.array.lux_icon_tokens)
        val icons = resources.obtainTypedArray(R.array.lux_icon_drawables)
        try {
            return tokens.indices.associate { tokens[it] to icons.getResourceId(it, 0) }
        } finally {
            icons.recycle()
        }
    }

    private companion object {
        private val IDS: Map<String, Int> =
            mapOf(
                "ad.countdown" to R.string.ad_countdown,
                "ad.countdown_compact" to R.string.ad_countdown_compact,
                "ad.pod_position" to R.string.ad_pod_position,
                "ad.pod_position_compact" to R.string.ad_pod_position_compact,
                "ad.skip" to R.string.ad_skip,
                "announce.ad_started" to R.string.announce_ad_started,
                "announce.behind_live_edge" to R.string.announce_behind_live_edge,
                "announce.error" to R.string.announce_error,
                "announce.live_edge" to R.string.announce_live_edge,
                "announce.pause" to R.string.announce_pause,
                "announce.play" to R.string.announce_play,
                "announce.seeked" to R.string.announce_seeked,
                "control.ad_learn_more" to R.string.control_ad_learn_more,
                "control.cancel" to R.string.control_cancel,
                "control.fullscreen" to R.string.control_fullscreen,
                "control.go_live" to R.string.control_go_live,
                "control.hdr" to R.string.control_hdr,
                "control.live" to R.string.control_live,
                "control.mute" to R.string.control_mute,
                "control.pause" to R.string.control_pause,
                "control.pip" to R.string.control_pip,
                "control.play" to R.string.control_play,
                "control.play_now" to R.string.control_play_now,
                "control.replay" to R.string.control_replay,
                "control.seek" to R.string.control_seek,
                "control.settings" to R.string.control_settings,
                "control.skip_ad" to R.string.control_skip_ad,
                "control.subtitles" to R.string.control_subtitles,
                "control.unmute" to R.string.control_unmute,
                "control.volume" to R.string.control_volume,
                "error.code_1001.advice" to R.string.error_code_1001_advice,
                "error.code_1001.title" to R.string.error_code_1001_title,
                "error.code_1002.advice" to R.string.error_code_1002_advice,
                "error.code_1002.title" to R.string.error_code_1002_title,
                "error.code_1006.advice" to R.string.error_code_1006_advice,
                "error.code_1006.title" to R.string.error_code_1006_title,
                "error.code_1010.advice" to R.string.error_code_1010_advice,
                "error.code_1010.title" to R.string.error_code_1010_title,
                "error.code_3001.advice" to R.string.error_code_3001_advice,
                "error.code_3001.title" to R.string.error_code_3001_title,
                "error.code_4001.advice" to R.string.error_code_4001_advice,
                "error.code_4001.title" to R.string.error_code_4001_title,
                "error.code_5001.advice" to R.string.error_code_5001_advice,
                "error.code_5001.title" to R.string.error_code_5001_title,
                "error.back" to R.string.error_back,
                "error.copied" to R.string.error_copied,
                "error.copy_code" to R.string.error_copy_code,
                "error.copy_details" to R.string.error_copy_details,
                "error.detail.attempts" to R.string.error_detail_attempts,
                "error.detail.attempts_of" to R.string.error_detail_attempts_of,
                "error.detail.codec" to R.string.error_detail_codec,
                "error.detail.name" to R.string.error_detail_name,
                "error.detail.reason" to R.string.error_detail_reason,
                "error.detail.server" to R.string.error_detail_server,
                "error.detail.server_reply" to R.string.error_detail_server_reply,
                "error.details" to R.string.error_details,
                "error.details_title" to R.string.error_details_title,
                "error.generic_advice" to R.string.error_generic_advice,
                "error.generic_title" to R.string.error_generic_title,
                "error.hide_details" to R.string.error_hide_details,
                "error.leave_fullscreen" to R.string.error_leave_fullscreen,
                "error.message" to R.string.error_message,
                "error.retry" to R.string.error_retry,
                "error.title" to R.string.error_title,
                "menu.audio" to R.string.menu_audio,
                "menu.captions" to R.string.menu_captions,
                "menu.captions.off" to R.string.menu_captions_off,
                "menu.close" to R.string.menu_close,
                "menu.literal" to R.string.menu_literal,
                "menu.codec" to R.string.menu_codec,
                "menu.picture" to R.string.menu_picture,
                "menu.plugin.correct" to R.string.menu_plugin_correct,
                "menu.plugin.wrong" to R.string.menu_plugin_wrong,
                "menu.quality" to R.string.menu_quality,
                "menu.quality.auto" to R.string.menu_quality_auto,
                "menu.quality.auto_now" to R.string.menu_quality_auto_now,
                "menu.quality.now" to R.string.menu_quality_now,
                "menu.quality.playing_now" to R.string.menu_quality_playing_now,
                "menu.speed" to R.string.menu_speed,
                "menu.speed.normal" to R.string.menu_speed_normal,
                "menu.subtitles" to R.string.menu_subtitles,
                "notice.attempt" to R.string.notice_attempt,
                "notice.behind_live" to R.string.notice_behind_live,
                "notice.connection_lost" to R.string.notice_connection_lost,
                "notice.connection_restored" to R.string.notice_connection_restored,
                "notice.dismiss" to R.string.notice_dismiss,
                "notice.hdr_lost" to R.string.notice_hdr_lost,
                "notice.incomplete" to R.string.notice_incomplete,
                "notice.live_ended" to R.string.notice_live_ended,
                "notice.reconnecting" to R.string.notice_reconnecting,
                "notice.subtitles" to R.string.notice_subtitles,
                "notice.up_next" to R.string.notice_up_next,
                "notice.up_next_in" to R.string.notice_up_next_in,
                "seek.ad_mark" to R.string.seek_ad_mark,
                "statistics.audio" to R.string.statistics_audio,
                "statistics.bitrate" to R.string.statistics_bitrate,
                "statistics.buffer" to R.string.statistics_buffer,
                "statistics.close" to R.string.statistics_close,
                "statistics.code" to R.string.statistics_code,
                "statistics.codec" to R.string.statistics_codec,
                "statistics.copied" to R.string.statistics_copied,
                "statistics.copy" to R.string.statistics_copy,
                "statistics.decoder" to R.string.statistics_decoder,
                "statistics.dropped" to R.string.statistics_dropped,
                "statistics.dropped_frames" to R.string.statistics_dropped_frames,
                "statistics.hardware" to R.string.statistics_hardware,
                "statistics.last_code" to R.string.statistics_last_code,
                "statistics.live_delay" to R.string.statistics_live_delay,
                "statistics.network" to R.string.statistics_network,
                "statistics.now" to R.string.statistics_now,
                "statistics.progress" to R.string.statistics_progress,
                "statistics.quality" to R.string.statistics_quality,
                "statistics.quality_auto" to R.string.statistics_quality_auto,
                "statistics.quality_auto_device" to R.string.statistics_quality_auto_device,
                "statistics.quality_auto_setting" to R.string.statistics_quality_auto_setting,
                "statistics.quality_auto_size" to R.string.statistics_quality_auto_size,
                "statistics.quality_changes" to R.string.statistics_quality_changes,
                "statistics.quality_chosen" to R.string.statistics_quality_chosen,
                "statistics.short" to R.string.statistics_short,
                "statistics.software" to R.string.statistics_software,
                "statistics.stall" to R.string.statistics_stall,
                "statistics.stalls" to R.string.statistics_stalls,
                "statistics.swipe" to R.string.statistics_swipe,
                "statistics.time_to_start" to R.string.statistics_time_to_start,
                "statistics.title" to R.string.statistics_title,
                "statistics.value_ahead" to R.string.statistics_value_ahead,
                "statistics.value_average" to R.string.statistics_value_average,
                "statistics.value_dropped" to R.string.statistics_value_dropped,
                "statistics.video" to R.string.statistics_video,
                "time.behind_live" to R.string.time_behind_live,
                "value.live" to R.string.value_live,
                "value.muted" to R.string.value_muted,
                "value.percent" to R.string.value_percent,
                "value.time_of_total" to R.string.value_time_of_total,
            )
    }
}

internal fun formatClock(micros: Long): String {
    val whole = micros.coerceAtLeast(0L) / MICROS_PER_SECOND
    val hours = whole / SECONDS_PER_HOUR
    val minutes = whole % SECONDS_PER_HOUR / SECONDS_PER_MINUTE
    val seconds = whole % SECONDS_PER_MINUTE
    return if (hours > 0) {
        String.format(Locale.ROOT, "%d:%02d:%02d", hours, minutes, seconds)
    } else {
        String.format(Locale.ROOT, "%d:%02d", minutes, seconds)
    }
}

private const val MICROS_PER_SECOND = 1_000_000L
private const val SECONDS_PER_MINUTE = 60L
private const val SECONDS_PER_HOUR = 3600L
