#ifndef TEST_UMBRA_PIPELINE_OUTPUT_MODE_CAPABILITIES_H_
#define TEST_UMBRA_PIPELINE_OUTPUT_MODE_CAPABILITIES_H_

#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"

namespace umbra::pipeline::test {

class OutputModeCapabilities final : public penumbra::CapabilityProvider {
 public:
  explicit OutputModeCapabilities(penumbra::OutputModes modes,
                                  bool supported = true,
                                  absl::Status status = absl::OkStatus())
      : modes_(modes), supported_(supported), status_(std::move(status)) {}

  [[nodiscard]] absl::StatusOr<penumbra::DecodingCapability> QueryDecoding(
      const penumbra::CapabilityRequest& request) const override {
    static_cast<void>(request);
    if (!status_.ok()) {
      return status_;
    }
    return penumbra::DecodingCapability{
        .supported = supported_,
        .smooth = supported_,
        .power_efficient = false,
        .preferred_output_mode = modes_.texture
                                     ? penumbra::OutputMode::kTexture
                                     : penumbra::OutputMode::kPunchOut,
        .output_modes = modes_,
        .accepts_fragments = false};
  }

  [[nodiscard]] absl::StatusOr<bool> CanChangeType(
      const penumbra::StreamConfig& from,
      const penumbra::StreamConfig& to) const override {
    static_cast<void>(from);
    static_cast<void>(to);
    return false;
  }

 private:
  penumbra::OutputModes modes_;
  bool supported_;
  absl::Status status_;
};

inline constexpr penumbra::OutputModes kPunchOutOnly{.texture = false,
                                                     .punch_out = true};
inline constexpr penumbra::OutputModes kEitherOutput{.texture = true,
                                                     .punch_out = true};

}

#endif
