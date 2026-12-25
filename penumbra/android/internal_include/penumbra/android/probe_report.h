#ifndef PENUMBRA_ANDROID_PROBE_REPORT_H_
#define PENUMBRA_ANDROID_PROBE_REPORT_H_

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/android/platform_probe.h"

namespace penumbra::android {

absl::StatusOr<std::vector<DecoderDescription>> ParseDecoderReport(
    std::string_view report);

absl::StatusOr<DeviceProfile> ParseDeviceReport(std::string_view report);

VideoSupport ParseVideoSupport(int32_t bits);

absl::StatusOr<DisplayDescription> ParseDisplayReport(
    std::span<const int32_t> report);

absl::StatusOr<AudioOutputDescription> ParseAudioReport(
    std::span<const int32_t> report);

}

#endif
