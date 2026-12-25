#ifndef PENUMBRA_ANDROID_CAPABILITY_PROVIDER_H_
#define PENUMBRA_ANDROID_CAPABILITY_PROVIDER_H_

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/android/platform_probe.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/reference_player/codec_string.h"
#include "penumbra/reference_player/decoder_blocklist.h"
#include "penumbra/reference_player/decoder_blocklist_table.h"

namespace penumbra::android {

struct DecodePolicy {
  bool allow_software_decoders = true;
  std::span<const BlocklistEntry> blocklist = kDecoderBlocklist;
  std::vector<std::string> ignored_blocklist_entries;
};

struct OutputCapabilities {
  DisplayDescription display;
  AudioOutputDescription audio;

  friend bool operator==(const OutputCapabilities&,
                         const OutputCapabilities&) = default;
};

class AndroidCapabilityProvider : public CapabilityProvider {
 public:
  AndroidCapabilityProvider(std::shared_ptr<PlatformProbe> probe,
                            DecodePolicy policy);
  AndroidCapabilityProvider(const AndroidCapabilityProvider&) = delete;
  AndroidCapabilityProvider& operator=(const AndroidCapabilityProvider&) =
      delete;
  ~AndroidCapabilityProvider() override;

  [[nodiscard]] absl::StatusOr<DecodingCapability> QueryDecoding(
      const CapabilityRequest& request) const override;
  [[nodiscard]] absl::StatusOr<bool> CanChangeType(
      const StreamConfig& from, const StreamConfig& to) const override;

  [[nodiscard]] absl::StatusOr<OutputCapabilities> QueryOutput() const;
  void SetChangeObserver(std::function<void()> observer);
  void NotifyPlatformChanged();

 private:
  struct Match {
    const DecoderDescription* decoder = nullptr;
    bool smooth = false;
  };

  void DropStaleLocked() const;
  [[nodiscard]] absl::StatusOr<const std::vector<DecoderDescription>*>
  DecodersLocked() const;
  [[nodiscard]] absl::StatusOr<OutputCapabilities> OutputLocked() const;
  [[nodiscard]] absl::StatusOr<const DeviceProfile*> DeviceLocked() const;
  [[nodiscard]] absl::StatusOr<bool> OutputShowsLocked(
      std::string_view hdr_format, CodecId codec) const;
  [[nodiscard]] absl::StatusOr<std::vector<Match>> MatchesLocked(
      const CapabilityRequest& request) const;
  [[nodiscard]] absl::StatusOr<std::optional<Match>> MatchVideoLocked(
      const DecoderDescription& decoder,
      const reference_player::ParsedCodec& codec,
      const CapabilityRequest& request) const;
  [[nodiscard]] absl::StatusOr<DecodingCapability> EvaluateLocked(
      const CapabilityRequest& request) const;

  std::shared_ptr<PlatformProbe> probe_;
  const DecodePolicy policy_;
  std::atomic<uint64_t> platform_epoch_ = 0;

  mutable std::mutex mutex_;
  mutable uint64_t cached_epoch_ = 0;
  mutable std::optional<std::vector<DecoderDescription>> decoders_;
  mutable std::optional<OutputCapabilities> output_;
  mutable std::optional<DeviceProfile> device_;
  mutable std::unordered_map<std::string, DecodingCapability> cache_;

  std::mutex observer_mutex_;
  std::function<void()> observer_;
};

}

#endif
