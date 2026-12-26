#include "penumbra/android/probe_report.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_split.h"
#include "penumbra/android/platform_probe.h"
#include "penumbra/reference_player/decoder_blocklist.h"

namespace penumbra::android {
namespace {

constexpr int32_t kHardwareFlag = 1;
constexpr int32_t kSoftwareFlag = 2;
constexpr int32_t kAdaptiveFlag = 4;
constexpr int32_t kSecureFlag = 8;
constexpr int32_t kTunneledFlag = 16;

constexpr int32_t kSizeSupportedBit = 1;
constexpr int32_t kRateSupportedBit = 2;
constexpr int32_t kPerformancePointsKnownBit = 4;
constexpr int32_t kPerformancePointCoveredBit = 8;

constexpr int32_t kDolbyVisionType = 1;
constexpr int32_t kHdr10Type = 2;
constexpr int32_t kHlgType = 3;
constexpr int32_t kHdr10PlusType = 4;

constexpr size_t kDisplayHeaderValues = 2;
constexpr size_t kValuesPerMode = 3;

absl::Status Malformed(std::string_view what) {
  return absl::DataLossError(std::string("malformed probe report: ") +
                             std::string(what));
}

}

absl::StatusOr<std::vector<DecoderDescription>> ParseDecoderReport(
    std::string_view report) {
  std::vector<DecoderDescription> decoders;
  for (const std::string_view line :
       absl::StrSplit(report, '\n', absl::SkipEmpty())) {
    const std::vector<std::string_view> fields = absl::StrSplit(line, '\t');
    if (fields.size() != 6 || fields[0].empty() || fields[1].empty()) {
      return Malformed("decoder line");
    }
    int32_t flags = 0;
    DecoderDescription decoder;
    if (!absl::SimpleAtoi(fields[2], &flags) ||
        !absl::SimpleAtoi(fields[3], &decoder.maximum_input_channels)) {
      return Malformed("decoder number");
    }
    decoder.name = std::string(fields[0]);
    decoder.mime_type = std::string(fields[1]);
    decoder.hardware_accelerated = (flags & kHardwareFlag) != 0;
    decoder.software_only = (flags & kSoftwareFlag) != 0;
    decoder.adaptive_playback = (flags & kAdaptiveFlag) != 0;
    decoder.secure_only = (flags & kSecureFlag) != 0;
    decoder.tunneled_only = (flags & kTunneledFlag) != 0;
    for (const std::string_view pair :
         absl::StrSplit(fields[4], ',', absl::SkipEmpty())) {
      const std::vector<std::string_view> parts = absl::StrSplit(pair, ':');
      ProfileLevel profile_level;
      if (parts.size() != 2 ||
          !absl::SimpleAtoi(parts[0], &profile_level.profile) ||
          !absl::SimpleAtoi(parts[1], &profile_level.level)) {
        return Malformed("profile level");
      }
      decoder.profile_levels.push_back(profile_level);
    }
    for (const std::string_view pair :
         absl::StrSplit(fields[5], ',', absl::SkipEmpty())) {
      const std::vector<std::string_view> parts = absl::StrSplit(pair, ':');
      SampleRateRange range;
      if (parts.size() != 2 || !absl::SimpleAtoi(parts[0], &range.minimum_hz) ||
          !absl::SimpleAtoi(parts[1], &range.maximum_hz) ||
          range.minimum_hz <= 0 || range.maximum_hz < range.minimum_hz) {
        return Malformed("sample rate range");
      }
      decoder.sample_rates.push_back(range);
    }
    decoders.push_back(std::move(decoder));
  }
  return decoders;
}

absl::StatusOr<DeviceProfile> ParseDeviceReport(std::string_view report) {
  const std::vector<std::string_view> fields = absl::StrSplit(report, '\t');
  int32_t api_level = 0;
  if (fields.size() != 2 || !absl::SimpleAtoi(fields[0], &api_level) ||
      api_level <= 0) {
    return Malformed("device");
  }
  DeviceProfile device;
  device.port = "android";
  device.os_version = std::string(fields[0]);
  device.device_model = std::string(fields[1]);
  return device;
}

VideoSupport ParseVideoSupport(int32_t bits) {
  VideoSupport support;
  support.size_supported = (bits & kSizeSupportedBit) != 0;
  support.rate_supported = (bits & kRateSupportedBit) != 0;
  if ((bits & kPerformancePointsKnownBit) != 0) {
    support.covered_by_performance_point =
        (bits & kPerformancePointCoveredBit) != 0;
  }
  return support;
}

absl::StatusOr<DisplayDescription> ParseDisplayReport(
    std::span<const int32_t> report) {
  if (report.size() < kDisplayHeaderValues || report[1] < 0 ||
      (report.size() - kDisplayHeaderValues) % kValuesPerMode != 0 ||
      (report.size() - kDisplayHeaderValues) / kValuesPerMode !=
          static_cast<size_t>(report[1])) {
    return Malformed("display");
  }
  DisplayDescription display;
  const int32_t types = report[0];
  display.dolby_vision = (types & (1 << kDolbyVisionType)) != 0;
  display.hdr10 = (types & (1 << kHdr10Type)) != 0;
  display.hlg = (types & (1 << kHlgType)) != 0;
  display.hdr10_plus = (types & (1 << kHdr10PlusType)) != 0;
  for (size_t i = kDisplayHeaderValues; i < report.size();
       i += kValuesPerMode) {
    display.modes.push_back({.width = report[i],
                             .height = report[i + 1],
                             .refresh_rate_millihertz = report[i + 2]});
  }
  return display;
}

absl::StatusOr<AudioOutputDescription> ParseAudioReport(
    std::span<const int32_t> report) {
  if (report.empty() || report[0] < 0) {
    return Malformed("audio output");
  }
  AudioOutputDescription audio;
  audio.maximum_channels = report[0];
  audio.encodings.assign(report.begin() + 1, report.end());
  return audio;
}

}
