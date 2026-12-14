#include "umbra/drm/encrypted_events.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "umbra/drm/drm.h"

namespace umbra::drm {

std::string KeyIdsInitData(std::span<const KeyId> key_ids) {
  std::string json = "{\"kids\":[";
  for (size_t index = 0; index < key_ids.size(); ++index) {
    const std::string_view raw(
        reinterpret_cast<const char*>(key_ids[index].data()),
        key_ids[index].size());
    absl::StrAppend(&json, index == 0 ? "\"" : ",\"",
                    absl::WebSafeBase64Escape(raw), "\"");
  }
  absl::StrAppend(&json, "]}");
  return json;
}

void EncryptedEventTracker::AddProtectionHeaders(
    std::span<const ProtectionHeaderBox> headers) {
  for (const ProtectionHeaderBox& header : headers) {
    if (headers_.size() >= kMaxTrackedProtectionHeaders) {
      return;
    }
    if (std::ranges::find(headers_, header) == headers_.end()) {
      headers_.push_back(header);
    }
  }
}

std::optional<EncryptedEvent> EncryptedEventTracker::OnKeyId(
    const KeyId& key_id) {
  if (seen_.contains(key_id) || seen_.size() >= kMaxTrackedKeyIds) {
    return std::nullopt;
  }
  seen_.insert(key_id);
  EncryptedEvent event;
  event.key_id = key_id;
  for (const ProtectionHeaderBox& header : headers_) {
    if (header.key_ids.empty() ||
        std::ranges::find(header.key_ids, key_id) != header.key_ids.end()) {
      event.init_data.insert(event.init_data.end(), header.box.begin(),
                             header.box.end());
    }
  }
  if (event.init_data.empty()) {
    const std::string json = KeyIdsInitData(std::span(&key_id, 1));
    event.init_data_type = InitDataType::kKeyIds;
    event.init_data.assign(json.begin(), json.end());
  }
  return event;
}

}
