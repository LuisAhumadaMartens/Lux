#ifndef UMBRA_PLAYER_STATISTICS_H_
#define UMBRA_PLAYER_STATISTICS_H_

#include <cstdint>
#include <optional>

namespace umbra::player {

enum class MetricStability {
  kStable,
  kUnstable,
};

template <typename T>
struct Statistic {
  std::optional<T> value;
  MetricStability stability = MetricStability::kStable;
};

enum class RenditionCapReason {
  kDisplay,
  kDecode,
  kSetting,
};

enum class PlaybackPathKind {
  kPipeline,
  kUrlPlayer,
};

enum class PlaybackPathReason {
  kDefault,
  kRequested,
  kExternalPlayback,
  kInterstitials,
  kNoUrlPlayer,
  kUnsupportedSource,
};

struct UnstableDebugStatistics {
  Statistic<std::uint64_t> events_received{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int64_t> last_event_timestamp_ms{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int32_t> display_width{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int32_t> display_height{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int32_t> overload_height{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int32_t> rendition_cap_height{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<RenditionCapReason> rendition_cap_reason{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int64_t> live_target_latency_ms{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int64_t> live_min_latency_ms{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int64_t> live_max_latency_ms{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<PlaybackPathKind> playback_path{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<PlaybackPathReason> playback_path_reason{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<double> transport_round_trip_ms{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::int64_t> transport_latency_ms{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::uint64_t> transport_packets_received{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::uint64_t> transport_packets_lost{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::uint64_t> transport_packets_retransmitted{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::uint64_t> transport_packets_dropped{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
  Statistic<std::uint64_t> audio_underruns{
      .value = std::nullopt, .stability = MetricStability::kUnstable};
};

struct StatisticsSnapshot {
  Statistic<double> average_initial_startup_time_s;
  Statistic<std::uint64_t> startup_failures;
  Statistic<double> playback_failure_percentage;
  Statistic<double> average_playback_stalled_count;
  Statistic<double> average_stalled_time_percentage;
  Statistic<double> average_playback_bitrate_kbps;
  Statistic<double> average_segment_bitrate_bps;
  Statistic<std::uint64_t> rendition_switch_count;
  Statistic<std::uint64_t> dropped_frames;
  Statistic<double> live_latency_ms;
  std::optional<UnstableDebugStatistics> unstable_debug;
};

}

#endif
