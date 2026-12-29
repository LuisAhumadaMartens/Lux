#ifndef PENUMBRA_APPLE_CAPABILITY_PROVIDER_H_
#define PENUMBRA_APPLE_CAPABILITY_PROVIDER_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {

enum class DecodeSessionKind : uint8_t {
  kUnknown,
  kNone,
  kSoftware,
  kHardware,
};

class PlatformProbe {
 public:
  virtual ~PlatformProbe() = default;
  [[nodiscard]] virtual bool IsHardwareDecodeSupported(CodecId codec) const = 0;
  [[nodiscard]] virtual DecodeSessionKind ProbeDecodeSession(
      const StreamInfo& stream) const = 0;
  [[nodiscard]] virtual int32_t MaximumOutputChannels() const = 0;
  [[nodiscard]] virtual bool EligibleForHdrPlayback() const = 0;
};

struct OutputCapabilities {
  int32_t maximum_output_channels = 0;
  bool hdr_eligible = false;

  friend constexpr bool operator==(const OutputCapabilities&,
                                   const OutputCapabilities&) = default;
};

enum class VideoDecodePath : uint8_t {
  kNone,
  kSystem,
  kSoftware,
};

class AppleCapabilityProvider : public CapabilityProvider {
 public:
  explicit AppleCapabilityProvider(
      std::shared_ptr<const PlatformProbe> probe,
      std::vector<CodecId> software_video_codecs = {});

  [[nodiscard]] absl::StatusOr<DecodingCapability> QueryDecoding(
      const CapabilityRequest& request) const override;
  [[nodiscard]] absl::StatusOr<bool> CanChangeType(
      const StreamConfig& from, const StreamConfig& to) const override;

  [[nodiscard]] VideoDecodePath SelectVideoPath(
      const StreamInfo& stream, HardwarePreference preference) const;

  [[nodiscard]] OutputCapabilities QueryOutput() const;
  void Invalidate();

 private:
  [[nodiscard]] absl::StatusOr<DecodingCapability> Evaluate(
      const CapabilityRequest& request) const;
  [[nodiscard]] absl::StatusOr<DecodingCapability> EvaluateVideo(
      const CapabilityRequest& request) const;
  void DropStaleAnswers() const;

  [[nodiscard]] bool DecodesInSoftware(CodecId codec) const;

  std::shared_ptr<const PlatformProbe> probe_;
  std::vector<CodecId> software_video_codecs_;
  std::atomic<uint64_t> invalidations_ = 0;
  mutable std::mutex mutex_;
  mutable uint64_t dropped_invalidations_ = 0;
  mutable std::unordered_map<std::string, DecodingCapability> cache_;
  mutable std::optional<OutputCapabilities> output_;
};

}

#endif
