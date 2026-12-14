#ifndef UMBRA_DRM_ENCRYPTED_EVENTS_H_
#define UMBRA_DRM_ENCRYPTED_EVENTS_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "umbra/drm/drm.h"

namespace umbra::drm {

using KeyId = std::array<uint8_t, 16>;

struct ProtectionHeaderBox {
  std::vector<KeyId> key_ids;
  std::vector<uint8_t> box;

  friend bool operator==(const ProtectionHeaderBox&,
                         const ProtectionHeaderBox&) = default;
};

struct EncryptedEvent {
  InitDataType init_data_type = InitDataType::kCenc;
  std::vector<uint8_t> init_data;
  KeyId key_id{};
};

inline constexpr size_t kMaxTrackedProtectionHeaders = 64;
inline constexpr size_t kMaxTrackedKeyIds = 4096;

[[nodiscard]] std::string KeyIdsInitData(std::span<const KeyId> key_ids);

class EncryptedEventTracker {
 public:
  void AddProtectionHeaders(std::span<const ProtectionHeaderBox> headers);
  [[nodiscard]] std::optional<EncryptedEvent> OnKeyId(const KeyId& key_id);

 private:
  std::vector<ProtectionHeaderBox> headers_;
  std::set<KeyId> seen_;
};

}

#endif
