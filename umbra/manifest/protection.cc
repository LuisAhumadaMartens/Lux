#include "umbra/manifest/protection.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/escaping.h"
#include "penumbra/interface/encryption_info.h"
#include "umbra/codec/pssh.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/validate.h"
#include "umbra/observability/log.h"

namespace umbra::manifest {
namespace {

constexpr std::size_t kBoxHeaderBytes = 32;

std::uint32_t ReadBigEndian32(std::span<const std::uint8_t> bytes,
                              std::size_t offset) {
  return (static_cast<std::uint32_t>(bytes[offset]) << 24) |
         (static_cast<std::uint32_t>(bytes[offset + 1]) << 16) |
         (static_cast<std::uint32_t>(bytes[offset + 2]) << 8) |
         bytes[offset + 3];
}

void AppendBigEndian32(std::uint32_t value, std::vector<std::uint8_t>& out) {
  out.push_back(static_cast<std::uint8_t>(value >> 24));
  out.push_back(static_cast<std::uint8_t>(value >> 16));
  out.push_back(static_cast<std::uint8_t>(value >> 8));
  out.push_back(static_cast<std::uint8_t>(value));
}

std::optional<std::vector<std::uint8_t>> DecodeDataUri(std::string_view uri) {
  constexpr std::string_view kScheme = "data:";
  if (uri.size() < kScheme.size() ||
      !std::equal(kScheme.begin(), kScheme.end(), uri.begin(),
                  [](char expected, char actual) {
                    return expected == (actual >= 'A' && actual <= 'Z'
                                            ? actual + 32
                                            : actual);
                  })) {
    return std::nullopt;
  }
  const std::size_t comma = uri.find(',');
  if (comma == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view header =
      uri.substr(kScheme.size(), comma - kScheme.size());
  if (!header.ends_with(";base64")) {
    return std::nullopt;
  }
  std::string decoded;
  if (!absl::Base64Unescape(uri.substr(comma + 1), &decoded) ||
      decoded.empty() || decoded.size() > kMaxInitDataBytes) {
    return std::nullopt;
  }
  return std::vector<std::uint8_t>(decoded.begin(), decoded.end());
}

std::optional<SystemId> SystemIdForKeySystem(KeySystem key_system) {
  switch (key_system) {
    case KeySystem::kWidevine:
      return kWidevineSystemId;
    case KeySystem::kPlayReady:
      return kPlayReadySystemId;
    case KeySystem::kFairPlay:
      return kFairPlaySystemId;
    case KeySystem::kIdentity:
    case KeySystem::kUnknown:
      return std::nullopt;
  }
  return std::nullopt;
}

std::optional<std::vector<std::uint8_t>> HlsInitData(const KeyReference& key,
                                                     const SystemId& system) {
  if (key.key_system == KeySystem::kFairPlay) {
    if (key.uri.empty() || key.uri.size() > kMaxInitDataBytes) {
      return std::nullopt;
    }
    return std::vector<std::uint8_t>(key.uri.begin(), key.uri.end());
  }
  auto decoded = DecodeDataUri(key.uri);
  if (!decoded.has_value()) {
    return std::nullopt;
  }
  if (key.key_system == KeySystem::kPlayReady &&
      !ProtectionHeaderSystemId(*decoded).has_value()) {
    return PlayReadyHeaderBox(*decoded);
  }
  if (ProtectionHeaderSystemId(*decoded) != system) {
    return std::nullopt;
  }
  return decoded;
}

void AddInitData(const SystemId& system, std::vector<std::uint8_t> data,
                 ProtectionInfo& info) {
  if (std::ranges::find(info.system_ids, system) == info.system_ids.end() &&
      info.system_ids.size() < kMaxProtectionEntries) {
    info.system_ids.push_back(system);
  }
  InitData init_data{.system_id = system, .data = std::move(data)};
  if (std::ranges::find(info.init_data, init_data) == info.init_data.end() &&
      info.init_data.size() < kMaxProtectionEntries) {
    info.init_data.push_back(std::move(init_data));
  }
}

bool IsSampleMethod(KeyMethod method) {
  return method == KeyMethod::kSampleAes || method == KeyMethod::kSampleAesCtr;
}

}

bool IsKnownSystemId(const SystemId& id) {
  constexpr std::array<SystemId, 5> known = {
      kWidevineSystemId, kPlayReadySystemId, kFairPlaySystemId, kCommonSystemId,
      kClearKeySystemId};
  return std::ranges::find(known, id) != known.end();
}

std::optional<SystemId> ProtectionHeaderSystemId(
    std::span<const std::uint8_t> box) {
  if (box.size() < kBoxHeaderBytes || box[4] != 'p' || box[5] != 's' ||
      box[6] != 's' || box[7] != 'h') {
    return std::nullopt;
  }
  const std::uint32_t size = ReadBigEndian32(box, 0);
  std::size_t header = 8;
  if (size == 1) {
    if (box.size() < 40 || ReadBigEndian32(box, 8) != 0 ||
        ReadBigEndian32(box, 12) != box.size()) {
      return std::nullopt;
    }
    header = 16;
  } else if (size != box.size()) {
    return std::nullopt;
  }
  const auto parsed = codec::ParseProtectionSystemHeader(box.subspan(header));
  if (!parsed.ok() || parsed->version > 1) {
    return std::nullopt;
  }
  return parsed->system_id;
}

std::optional<std::vector<std::uint8_t>> PlayReadyHeaderBox(
    std::span<const std::uint8_t> object) {
  if (object.empty() || object.size() > kMaxInitDataBytes - kBoxHeaderBytes) {
    return std::nullopt;
  }
  std::vector<std::uint8_t> box;
  box.reserve(kBoxHeaderBytes + object.size());
  AppendBigEndian32(static_cast<std::uint32_t>(kBoxHeaderBytes + object.size()),
                    box);
  box.insert(box.end(), {'p', 's', 's', 'h', 0, 0, 0, 0});
  box.insert(box.end(), kPlayReadySystemId.begin(), kPlayReadySystemId.end());
  AppendBigEndian32(static_cast<std::uint32_t>(object.size()), box);
  box.insert(box.end(), object.begin(), object.end());
  return box;
}

std::optional<ProtectionInfo> ProtectionFromHlsKeys(
    std::span<const KeyReference> keys) {
  const auto first = std::ranges::find_if(
      keys, [](const KeyReference& key) { return IsSampleMethod(key.method); });
  if (first == keys.end()) {
    return std::nullopt;
  }
  ProtectionInfo info;
  info.scheme = first->method == KeyMethod::kSampleAes
                    ? penumbra::EncryptionScheme::kCbcs
                    : penumbra::EncryptionScheme::kCenc;
  for (const KeyReference& key : keys) {
    if (!IsSampleMethod(key.method)) {
      continue;
    }
    if (key.method != first->method) {
      LUX_LOG(kManifest, kWarning)
          << "HLS keys mix SAMPLE-AES and SAMPLE-AES-CTR; using the first";
      continue;
    }
    if (key.key_id.has_value() && !info.default_key_id.has_value()) {
      info.default_key_id = key.key_id;
    }
    if (key.key_system == KeySystem::kIdentity) {
      info.key_uri = key.uri;
      continue;
    }
    const std::optional<SystemId> system = SystemIdForKeySystem(key.key_system);
    if (!system.has_value()) {
      continue;
    }
    auto data = HlsInitData(key, *system);
    if (!data.has_value()) {
      LUX_LOG(kManifest, kWarning)
          << "HLS key has no usable key-system init data";
      continue;
    }
    AddInitData(*system, std::move(*data), info);
  }
  return info;
}

}
