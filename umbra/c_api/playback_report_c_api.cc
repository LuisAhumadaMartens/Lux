#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "absl/time/time.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/c_api/c_api.h"
#include "umbra/c_api/playback_report.h"
#include "umbra/c_api/player_bridge.h"
#include "umbra/player/player_access.h"
#include "umbra/ui/view_model_json.h"

namespace {

namespace player = umbra::player;
using umbra::player::internal::PlayerAccess;
using umbra::ui::JsonWriter;

lux_status Acquire(lux_handle handle, player::Player** acquired) {
  umbra::c_api::internal::PlayerBridge bridge;
  const lux_status status =
      umbra::c_api::internal::AcquirePlayer(handle, &bridge);
  *acquired = bridge.player;
  return status;
}

template <typename T>
void WriteNumber(JsonWriter& out, std::string_view key,
                 const std::optional<T>& value, double scale = 1.0) {
  out.Key(key);
  if (value.has_value()) {
    out.Double(static_cast<double>(*value) / scale);
  } else {
    out.Null();
  }
}

void WriteCodec(JsonWriter& out, const penumbra::StreamInfo& stream) {
  out.Key("codec");
  out.String(player::internal::CodecLabel(stream.codec));
  out.Key("codecString");
  out.String(stream.codec_string);
}

void WriteVideo(JsonWriter& out,
                const std::optional<penumbra::StreamInfo>& stream) {
  out.Key("video");
  const penumbra::VideoInfo* info =
      stream.has_value() ? std::get_if<penumbra::VideoInfo>(&stream->format)
                         : nullptr;
  if (info == nullptr) {
    out.Null();
    return;
  }
  out.Begin('{');
  out.Key("width");
  out.Int(penumbra::UprightWidth(*info));
  out.Key("height");
  out.Int(penumbra::UprightHeight(*info));
  out.Key("fps");
  if (info->frame_rate.is_positive()) {
    out.Double(static_cast<double>(info->frame_rate.numerator()) /
               static_cast<double>(info->frame_rate.denominator()));
  } else {
    out.Null();
  }
  out.Key("range");
  out.String(player::internal::VideoRangeLabel(*info));
  WriteCodec(out, *stream);
  out.End('}');
}

void WriteAudio(JsonWriter& out,
                const std::optional<penumbra::StreamInfo>& stream) {
  out.Key("audio");
  if (!stream.has_value()) {
    out.Null();
    return;
  }
  out.Begin('{');
  out.Key("language");
  out.String(stream->language);
  WriteCodec(out, *stream);
  out.End('}');
}

void WritePoint(JsonWriter& out,
                const umbra::observability::PlaybackHistoryPoint& point) {
  const auto& sample = point.sample;
  out.Begin('{');
  out.Key("age");
  out.Double(absl::ToDoubleSeconds(point.age));
  WriteNumber(out, "buffer", sample.buffer_ahead_ms, 1000.0);
  WriteNumber(out, "bandwidth", sample.bandwidth_bps);
  WriteNumber(out, "quality", sample.quality_bps);
  WriteNumber(out, "dropped", sample.dropped_frames);
  WriteNumber(out, "latency", sample.live_latency_ms, 1000.0);
  out.Key("stalled");
  out.Bool(sample.stalled);
  out.End('}');
}

std::string ReportToJson(const player::internal::PlaybackReport& report) {
  JsonWriter out(umbra::ui::JsonStyle::kCompact);
  out.Begin('{');
  out.Key("session");
  out.String(report.session_id);
  out.Key("version");
  out.String(LUX_VERSION);
  WriteNumber(out, "startup", report.startup_ms, 1000.0);
  out.Key("stalls");
  out.Int(static_cast<std::int64_t>(report.stalls.count));
  out.Key("stalledTime");
  out.Double(static_cast<double>(report.stalls.total_ms) / 1000.0);
  out.Key("switches");
  out.Int(static_cast<std::int64_t>(report.quality_changes));
  out.Key("dropped");
  out.Int(static_cast<std::int64_t>(report.dropped_frames));
  WriteNumber(out, "presented", report.presented_frames);
  out.Key("chosen");
  out.Bool(report.video_track_chosen);
  WriteVideo(out, report.video);
  WriteAudio(out, report.audio);
  out.Key("points");
  out.Begin('[');
  for (const auto& point : report.points) {
    WritePoint(out, point);
  }
  out.End(']');
  out.End('}');
  return out.Take();
}

}

lux_status lux_web_playback_report_enable(lux_handle player, uint8_t enabled) {
  player::Player* acquired = nullptr;
  if (const lux_status status = Acquire(player, &acquired); status != 0) {
    return status;
  }
  PlayerAccess::EnablePlaybackHistory(*acquired, enabled != 0);
  return LUX_STATUS_OK;
}

lux_status lux_web_playback_report_read(lux_handle player, char* json,
                                        size_t* json_size) {
  if (json_size == nullptr || (json == nullptr && *json_size != 0)) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  player::Player* acquired = nullptr;
  if (const lux_status status = Acquire(player, &acquired); status != 0) {
    return status;
  }
  const std::string text =
      ReportToJson(PlayerAccess::ReadPlaybackReport(*acquired));
  const std::size_t capacity = *json_size;
  *json_size = text.size();
  if (json == nullptr || capacity < text.size()) {
    return LUX_STATUS_BUFFER_TOO_SMALL;
  }
  std::ranges::copy(text, json);
  return LUX_STATUS_OK;
}
