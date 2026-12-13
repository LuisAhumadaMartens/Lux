#ifndef UMBRA_DEMUX_MP4_PROTECTION_H_
#define UMBRA_DEMUX_MP4_PROTECTION_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "absl/status/statusor.h"
#include "penumbra/interface/encryption_info.h"

namespace umbra::demux {

struct ProtectionParams {
  bool is_protected = false;
  uint8_t per_sample_iv_size = 0;
  std::array<uint8_t, 16> key_id{};
  std::optional<penumbra::EncryptionPattern> pattern;
  std::vector<uint8_t> constant_iv;

  friend bool operator==(const ProtectionParams&,
                         const ProtectionParams&) = default;
};

struct TrackProtection {
  uint32_t original_format = 0;
  uint32_t scheme_type = 0;
  penumbra::EncryptionScheme scheme = penumbra::EncryptionScheme::kCenc;
  ProtectionParams defaults;

  friend bool operator==(const TrackProtection&,
                         const TrackProtection&) = default;
};

struct SampleAuxiliaryInfo {
  std::vector<uint8_t> iv;
  std::vector<penumbra::SubsampleEntry> subsamples;

  friend bool operator==(const SampleAuxiliaryInfo&,
                         const SampleAuxiliaryInfo&) = default;
};

struct SampleGroupRun {
  uint32_t sample_count = 0;
  uint32_t description_index = 0;
};

struct SampleEncryptionBox {
  bool has_subsamples = false;
  std::optional<ProtectionParams> override_params;
  std::span<const uint8_t> entries;
  uint32_t sample_count = 0;
};

struct AuxiliaryInfoSizes {
  uint8_t default_size = 0;
  uint32_t sample_count = 0;
  std::vector<uint8_t> sizes;
};

[[nodiscard]] bool IsProtectedSampleEntry(uint32_t fourcc);

[[nodiscard]] absl::StatusOr<TrackProtection> ParseSinf(
    std::span<const uint8_t> payload);

[[nodiscard]] absl::StatusOr<std::vector<ProtectionParams>> ParseSeigGroups(
    std::span<const uint8_t> payload);

[[nodiscard]] absl::StatusOr<std::vector<SampleGroupRun>> ParseSeigRuns(
    std::span<const uint8_t> payload);

[[nodiscard]] absl::StatusOr<SampleEncryptionBox> ParseSenc(
    std::span<const uint8_t> payload);

[[nodiscard]] absl::StatusOr<SampleEncryptionBox> ParsePiffSenc(
    std::span<const uint8_t> payload);

[[nodiscard]] bool IsPiffSampleEncryption(std::span<const uint8_t> payload);

[[nodiscard]] absl::StatusOr<AuxiliaryInfoSizes> ParseSaiz(
    std::span<const uint8_t> payload);

[[nodiscard]] absl::StatusOr<std::vector<uint64_t>> ParseSaio(
    std::span<const uint8_t> payload);

[[nodiscard]] absl::StatusOr<std::vector<SampleAuxiliaryInfo>>
ReadSampleEncryptionEntries(const SampleEncryptionBox& box,
                            std::span<const uint8_t> iv_sizes);

[[nodiscard]] absl::StatusOr<SampleAuxiliaryInfo> ParseSampleAuxiliaryInfo(
    std::span<const uint8_t> bytes, uint8_t iv_size);

[[nodiscard]] std::shared_ptr<const penumbra::EncryptionInfo>
MakeSampleEncryption(const TrackProtection& track,
                     const ProtectionParams& params,
                     const SampleAuxiliaryInfo& aux);

}

#endif
