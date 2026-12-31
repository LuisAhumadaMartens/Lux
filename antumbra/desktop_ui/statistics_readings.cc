#include "lux/desktop_ui/statistics_readings.h"

#include <cmath>
#include <optional>
#include <string>
#include <variant>

#include "absl/time/time.h"
#include "lux/desktop_ui/statistics.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/statistics.h"
#include "umbra/player/tracks.h"

namespace lux::desktop_ui {
namespace {

using umbra::player::internal::PlayerAccess;

template <typename T>
std::optional<double> Scaled(const std::optional<T>& value, double scale) {
  return value.has_value() ? std::optional(static_cast<double>(*value) / scale)
                           : std::nullopt;
}

StatisticsCap CapOf(const umbra::player::StatisticsSnapshot& snapshot) {
  if (!snapshot.unstable_debug.has_value() ||
      !snapshot.unstable_debug->rendition_cap_reason.value.has_value()) {
    return StatisticsCap::kNone;
  }
  switch (*snapshot.unstable_debug->rendition_cap_reason.value) {
    case umbra::player::RenditionCapReason::kDisplay:
      return StatisticsCap::kDisplay;
    case umbra::player::RenditionCapReason::kDecode:
      return StatisticsCap::kDecode;
    case umbra::player::RenditionCapReason::kSetting:
      return StatisticsCap::kSetting;
  }
  return StatisticsCap::kNone;
}

void ReadVideo(StatisticsReadings& readings,
               const penumbra::StreamInfo& stream) {
  const auto* video = std::get_if<penumbra::VideoInfo>(&stream.format);
  if (video == nullptr) {
    return;
  }
  readings.width = penumbra::UprightWidth(*video);
  readings.height = penumbra::UprightHeight(*video);
  if (video->frame_rate.is_positive()) {
    readings.fps = static_cast<double>(video->frame_rate.numerator()) /
                   static_cast<double>(video->frame_rate.denominator());
  }
  readings.codec = umbra::player::internal::CodecLabel(stream.codec);
  readings.codec_string = stream.codec_string;
  readings.range = umbra::player::internal::VideoRangeLabel(*video);
}

}

StatisticsReadings ReadStatisticsReadings(umbra::player::Player& player) {
  const umbra::player::internal::PlaybackReport report =
      PlayerAccess::ReadPlaybackReport(player);
  const umbra::player::StatisticsSnapshot snapshot = player.Statistics(true);
  StatisticsReadings readings;
  readings.recorded = !report.session_id.empty();
  readings.session = report.session_id;
  readings.version = LUX_VERSION;
  readings.chosen = report.video_track_chosen;
  readings.cap = CapOf(snapshot);
  readings.stalls = report.stalls.count;
  readings.stalled_s = static_cast<double>(report.stalls.total_ms) / 1000.0;
  readings.switches = report.quality_changes;
  readings.dropped = report.dropped_frames;
  readings.presented = report.presented_frames;
  readings.hardware = report.hardware_video_decode;
  readings.startup_s = Scaled(report.startup_ms, 1000.0);
  readings.bitrate_kbps = snapshot.average_playback_bitrate_kbps.value;
  readings.live = std::isinf(player.duration());
  if (report.video.has_value()) {
    ReadVideo(readings, *report.video);
  }
  if (readings.width <= 0 || readings.height <= 0) {
    if (const auto picture = PlayerAccess::Picture(player)) {
      readings.width = picture->display_width;
      readings.height = picture->display_height;
    }
  }
  if (report.audio.has_value()) {
    readings.audio_codec =
        umbra::player::internal::CodecLabel(report.audio->codec);
    readings.audio_name = report.audio->language;
  }
  for (const umbra::player::AudioTrack& track : player.audio_tracks()) {
    if (track.enabled && !track.label.empty()) {
      readings.audio_name = track.label;
    }
  }
  readings.points.reserve(report.points.size());
  for (const auto& point : report.points) {
    const auto& sample = point.sample;
    readings.points.push_back(
        {.age_s = absl::ToDoubleSeconds(point.age),
         .buffer_s = Scaled(sample.buffer_ahead_ms, 1000.0),
         .bandwidth_bps = Scaled(sample.bandwidth_bps, 1.0),
         .quality_bps = Scaled(sample.quality_bps, 1.0),
         .dropped = Scaled(sample.dropped_frames, 1.0),
         .latency_s = Scaled(sample.live_latency_ms, 1000.0),
         .stalled = sample.stalled});
  }
  return readings;
}

}
