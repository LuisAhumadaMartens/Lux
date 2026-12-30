#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/base/json.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"
#include "umbra/c_api/player_bridge.h"
#include "umbra/observability/playback_history.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"

namespace {

namespace player = umbra::player;
using umbra::base::JsonNumber;
using umbra::base::JsonValue;
using umbra::player::internal::PlayerAccess;

lux_status Acquire(lux_handle handle, player::Player** acquired) {
  umbra::c_api::internal::PlayerBridge bridge;
  const lux_status status =
      umbra::c_api::internal::AcquirePlayer(handle, &bridge);
  *acquired = bridge.player;
  return status;
}

void Add(JsonValue::Object& object, std::string key, JsonValue value) {
  object.push_back({.key = std::move(key), .value = std::move(value)});
}

JsonValue Text(std::string_view text) {
  return {umbra::base::IsValidUtf8(text) ? std::string(text) : std::string()};
}

template <typename T>
JsonValue Number(T value) {
  const auto number = JsonNumber::FromLiteral(absl::StrCat(value));
  return number.has_value() ? JsonValue{*number} : JsonValue{nullptr};
}

template <typename T>
JsonValue Number(const std::optional<T>& value, double scale) {
  return value.has_value() ? Number(static_cast<double>(*value) / scale)
                           : JsonValue{nullptr};
}

void AddCodec(JsonValue::Object& object, const penumbra::StreamInfo& stream) {
  Add(object, "codec", Text(player::internal::CodecLabel(stream.codec)));
  Add(object, "codecString", Text(stream.codec_string));
}

JsonValue Video(const std::optional<penumbra::StreamInfo>& stream) {
  if (!stream.has_value()) {
    return {nullptr};
  }
  const penumbra::VideoInfo* info =
      std::get_if<penumbra::VideoInfo>(&stream->format);
  if (info == nullptr) {
    return {nullptr};
  }
  JsonValue::Object object;
  Add(object, "width", Number(penumbra::UprightWidth(*info)));
  Add(object, "height", Number(penumbra::UprightHeight(*info)));
  Add(object, "fps",
      info->frame_rate.is_positive()
          ? Number(static_cast<double>(info->frame_rate.numerator()) /
                   static_cast<double>(info->frame_rate.denominator()))
          : JsonValue{nullptr});
  Add(object, "range", Text(player::internal::VideoRangeLabel(*info)));
  AddCodec(object, *stream);
  return {std::move(object)};
}

JsonValue Audio(const std::optional<penumbra::StreamInfo>& stream) {
  if (!stream.has_value()) {
    return {nullptr};
  }
  JsonValue::Object object;
  Add(object, "language", Text(stream->language));
  AddCodec(object, *stream);
  return {std::move(object)};
}

JsonValue Point(const umbra::observability::PlaybackHistoryPoint& point) {
  const auto& sample = point.sample;
  JsonValue::Object object;
  Add(object, "age", Number(absl::ToDoubleSeconds(point.age)));
  Add(object, "buffer", Number(sample.buffer_ahead_ms, 1000.0));
  Add(object, "bandwidth", Number(sample.bandwidth_bps, 1.0));
  Add(object, "quality", Number(sample.quality_bps, 1.0));
  Add(object, "dropped", Number(sample.dropped_frames, 1.0));
  Add(object, "latency", Number(sample.live_latency_ms, 1000.0));
  Add(object, "stalled", {sample.stalled});
  return {std::move(object)};
}

JsonValue Report(const player::internal::PlaybackReport& report) {
  JsonValue::Object object;
  Add(object, "session", Text(report.session_id));
  Add(object, "version", Text(LUX_VERSION));
  Add(object, "startup", Number(report.startup_ms, 1000.0));
  Add(object, "stalls", Number(report.stalls.count));
  Add(object, "stalledTime",
      Number(static_cast<double>(report.stalls.total_ms) / 1000.0));
  Add(object, "switches", Number(report.quality_changes));
  Add(object, "dropped", Number(report.dropped_frames));
  Add(object, "presented", Number(report.presented_frames, 1.0));
  Add(object, "chosen", {report.video_track_chosen});
  Add(object, "video", Video(report.video));
  Add(object, "audio", Audio(report.audio));
  JsonValue::Array points;
  points.reserve(report.points.size());
  for (const auto& point : report.points) {
    points.push_back(Point(point));
  }
  Add(object, "points", {std::move(points)});
  return {std::move(object)};
}

}

lux_status lux_player_set_playback_report_enabled(lux_handle player,
                                                  uint8_t enabled) {
  if (enabled > 1) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  player::Player* acquired = nullptr;
  if (const lux_status status = Acquire(player, &acquired); status != 0) {
    return status;
  }
  PlayerAccess::EnablePlaybackHistory(*acquired, enabled != 0);
  return LUX_STATUS_OK;
}

lux_status lux_player_get_playback_report(lux_handle player, char* report,
                                          size_t* report_size) {
  player::Player* acquired = nullptr;
  if (const lux_status status = Acquire(player, &acquired); status != 0) {
    return status;
  }
  if (report_size == nullptr || (report == nullptr && *report_size != 0)) {
    return LUX_STATUS_INVALID_ARGUMENT;
  }
  const absl::StatusOr<std::string> text = umbra::base::SerializeCanonicalJson(
      Report(PlayerAccess::ReadPlaybackReport(*acquired)));
  if (!text.ok()) {
    return LUX_STATUS_UNSUPPORTED;
  }
  const std::size_t capacity = *report_size;
  *report_size = text->size();
  if (report == nullptr || capacity < text->size()) {
    return LUX_STATUS_BUFFER_TOO_SMALL;
  }
  std::ranges::copy(*text, report);
  return LUX_STATUS_OK;
}
