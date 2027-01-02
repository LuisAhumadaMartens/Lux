#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "fuzz_target.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"
#include "umbra/player/webvtt_parser.h"

namespace {

constexpr std::uint64_t kTimestampModulus = std::uint64_t{1} << 33;
constexpr double kTimestampPeriodSeconds =
    static_cast<double>(kTimestampModulus) / 90000.0;
constexpr double kToleranceSeconds = 0.001;

struct SegmentTiming {
  double start_seconds;
  double container_offset_seconds;
};

constexpr std::array<SegmentTiming, 3> kSegmentTimings = {
    {{.start_seconds = 0.0, .container_offset_seconds = 0.0},
     {.start_seconds = kTimestampPeriodSeconds,
      .container_offset_seconds = 0.0},
     {.start_seconds = 2.0 * kTimestampPeriodSeconds,
      .container_offset_seconds = 1.4}}};

void CheckMappedCues(
    const std::vector<umbra::player::TextCue>& parsed,
    const std::optional<umbra::player::internal::WebVttTimestampMap>& map,
    const SegmentTiming& timing) {
  std::vector<umbra::player::TextCue> cues = parsed;
  if (!umbra::player::internal::MapWebVttCues(
          cues, map, timing.start_seconds, timing.container_offset_seconds)) {
    return;
  }
  if (cues.size() > parsed.size()) {
    std::abort();
  }
  for (const umbra::player::TextCue& cue : cues) {
    if (!std::isfinite(cue.start_time) || !std::isfinite(cue.end_time) ||
        cue.end_time < cue.start_time) {
      std::abort();
    }
  }
}

void CheckNearestPeriod(std::uint64_t mpegts, const SegmentTiming& timing) {
  std::vector<umbra::player::TextCue> probe(1);
  const umbra::player::internal::WebVttTimestampMap origin{.local_seconds = 0.0,
                                                           .mpegts = mpegts};
  if (!umbra::player::internal::MapWebVttCues(
          probe, origin, timing.start_seconds,
          timing.container_offset_seconds) ||
      probe.size() != 1 ||
      std::abs(probe.front().start_time - timing.start_seconds) >
          (kTimestampPeriodSeconds / 2.0) + kToleranceSeconds) {
    std::abort();
  }
}

void CheckTimestampMapping(std::string_view input,
                           const std::vector<umbra::player::TextCue>& parsed) {
  const std::optional<umbra::player::internal::WebVttTimestampMap> map =
      umbra::player::internal::ParseWebVttTimestampMap(input);
  if (map.has_value() &&
      (!std::isfinite(map->local_seconds) || map->local_seconds < 0.0 ||
       map->mpegts >= kTimestampModulus)) {
    std::abort();
  }
  for (const SegmentTiming& timing : kSegmentTimings) {
    CheckMappedCues(parsed, map, timing);
    if (map.has_value()) {
      CheckNearestPeriod(map->mpegts, timing);
    }
  }
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
  const std::string_view input(reinterpret_cast<const char*>(data), size);
  const umbra::player::WebVttResult expected =
      umbra::player::WebVttParser::Parse(input);
  CheckTimestampMapping(input, expected.cues);
  static_cast<void>(
      umbra::player::WebVttParser::ParseWvttSample(input, 0.0, 1.0));
  static_cast<void>(umbra::player::WebVttParser::ParseWvttSample(
      input.substr(input.size() / 2), 0.0, 1.0, {},
      input.substr(0, input.size() / 2)));
  static_cast<void>(umbra::player::WebVttParser::ParseMatroskaBlock(
      input.substr(0, input.size() / 2), input.substr(input.size() / 2), 0.0,
      1.0));
  static_cast<void>(
      umbra::player::WebVttParser::ParseMatroskaBlock({}, input, 0.0, 1.0));
  umbra::player::WebVttParser parser;
  std::size_t cue_count = 0;
  const auto on_cue = [&cue_count](auto&& cue) {
    static_cast<void>(cue);
    ++cue_count;
  };
  const std::span<const std::uint8_t> bytes(data, size);
  const std::size_t split = size == 0 ? 0 : bytes.front() % (size + 1);
  parser.Feed(input.substr(0, split), on_cue);
  parser.Feed(input.substr(split), on_cue);
  const umbra::player::WebVttResult result = parser.Finish();
  if (cue_count != expected.cues.size() ||
      result.warnings.size() != expected.warnings.size()) {
    std::abort();
  }
  return 0;
}
