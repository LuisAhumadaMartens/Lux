#include "umbra/drm/clear_key.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encryption_info.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/codec/pssh.h"
#include "umbra/drm/drm.h"
#include "umbra/drm/license_wrapping.h"
#include "umbra/drm/sample_decryption.h"

namespace umbra::drm {
namespace {

constexpr ClearKeyId kCommonSystemId = {0x10, 0x77, 0xef, 0xec, 0xc0, 0xb2,
                                        0x4d, 0x02, 0xac, 0xe3, 0x3c, 0x1e,
                                        0x52, 0xe2, 0xfb, 0x4b};
constexpr size_t kBoxHeaderSize = 8;
constexpr size_t kMaxClearKeys = 256;

base::ErrorDetail ClearKeyError(base::ErrorCode code, std::string reason) {
  return {code,  base::ErrorCategory::kDrm,       base::ErrorSeverity::kFatal,
          false, {{"reason", std::move(reason)}}, nullptr};
}

void ZeroString(std::string& text) {
  SecureZero(
      std::span<uint8_t>(reinterpret_cast<uint8_t*>(text.data()), text.size()));
}

uint32_t ReadBigEndian32(std::span<const uint8_t> bytes) {
  return (static_cast<uint32_t>(bytes[0]) << 24) |
         (static_cast<uint32_t>(bytes[1]) << 16) |
         (static_cast<uint32_t>(bytes[2]) << 8) |
         static_cast<uint32_t>(bytes[3]);
}

bool DecodeId(std::string_view encoded, ClearKeyId& out) {
  std::string decoded;
  if (!absl::WebSafeBase64Unescape(encoded, &decoded) &&
      !absl::Base64Unescape(encoded, &decoded)) {
    return false;
  }
  const bool usable = decoded.size() == out.size();
  if (usable) {
    std::ranges::copy(decoded, out.begin());
  }
  ZeroString(decoded);
  return usable;
}

void AddUnique(std::vector<ClearKeyId>& ids, const ClearKeyId& id) {
  if (std::ranges::find(ids, id) == ids.end()) {
    ids.push_back(id);
  }
}

absl::StatusOr<std::vector<ClearKeyId>> IdsFromKeyIdsJson(
    std::span<const uint8_t> init_data) {
  if (!IsCompleteJson(init_data) || !IsJsonArrayAt("kids", init_data)) {
    return absl::InvalidArgumentError("keyids init data is not a key ID list");
  }
  std::vector<ClearKeyId> ids;
  for (size_t index = 0; index <= kMaxClearKeyIds; ++index) {
    absl::StatusOr<std::string> encoded =
        ReadJsonString(absl::StrCat("kids.", index), init_data);
    if (absl::IsNotFound(encoded.status())) {
      break;
    }
    if (index == kMaxClearKeyIds) {
      return absl::InvalidArgumentError("init data names too many key IDs");
    }
    ClearKeyId id{};
    if (!encoded.ok() || !DecodeId(*encoded, id)) {
      return absl::InvalidArgumentError("keyids init data has a bad key ID");
    }
    AddUnique(ids, id);
  }
  return ids;
}

absl::StatusOr<std::vector<ClearKeyId>> IdsFromPssh(
    std::span<const uint8_t> init_data) {
  std::vector<ClearKeyId> ids;
  while (!init_data.empty()) {
    if (init_data.size() < kBoxHeaderSize) {
      return absl::InvalidArgumentError("cenc init data ends inside a box");
    }
    const uint32_t size = ReadBigEndian32(init_data);
    if (size < kBoxHeaderSize || size > init_data.size()) {
      return absl::InvalidArgumentError("cenc init data has a bad box size");
    }
    const std::span<const uint8_t> type_bytes = init_data.subspan(4, 4);
    const std::string_view type(
        reinterpret_cast<const char*>(type_bytes.data()), type_bytes.size());
    if (type != "pssh") {
      return absl::InvalidArgumentError("cenc init data holds a non-pssh box");
    }
    const auto header = codec::ParseProtectionSystemHeader(
        init_data.subspan(kBoxHeaderSize, size - kBoxHeaderSize));
    if (!header.ok()) {
      return absl::InvalidArgumentError("cenc init data has a bad pssh box");
    }
    if (header->system_id == kCommonSystemId) {
      for (const ClearKeyId& id : header->key_ids) {
        AddUnique(ids, id);
        if (ids.size() > kMaxClearKeyIds) {
          return absl::InvalidArgumentError("init data names too many key IDs");
        }
      }
    }
    init_data = init_data.subspan(size);
  }
  return ids;
}

}

ClearKeyEntry::ClearKeyEntry(ClearKeyEntry&& other) noexcept
    : key_id(other.key_id), key(other.key) {
  SecureZero(other.key);
}

ClearKeyEntry& ClearKeyEntry::operator=(ClearKeyEntry&& other) noexcept {
  if (this != &other) {
    key_id = other.key_id;
    key = other.key;
    SecureZero(other.key);
  }
  return *this;
}

ClearKeyEntry::~ClearKeyEntry() { SecureZero(key); }

absl::StatusOr<std::vector<ClearKeyId>> ClearKeyIdsFromInitData(
    InitDataType type, std::span<const uint8_t> init_data) {
  absl::StatusOr<std::vector<ClearKeyId>> ids;
  switch (type) {
    case InitDataType::kKeyIds:
      ids = IdsFromKeyIdsJson(init_data);
      break;
    case InitDataType::kCenc:
      ids = IdsFromPssh(init_data);
      break;
    case InitDataType::kSkd:
      return absl::UnimplementedError("ClearKey does not take skd init data");
  }
  if (ids.ok() && ids->empty()) {
    return absl::InvalidArgumentError("init data names no ClearKey key IDs");
  }
  if (ids.ok() && ids->size() > kMaxClearKeyIds) {
    return absl::InvalidArgumentError("init data names too many key IDs");
  }
  return ids;
}

std::string ClearKeyLicenseRequest(std::span<const ClearKeyId> key_ids) {
  std::string request = R"({"kids":[)";
  for (size_t index = 0; index < key_ids.size(); ++index) {
    const std::string_view bytes(
        reinterpret_cast<const char*>(key_ids[index].data()),
        key_ids[index].size());
    absl::StrAppend(&request, index == 0 ? "" : ",", "\"",
                    absl::WebSafeBase64Escape(bytes), "\"");
  }
  absl::StrAppend(&request, R"(],"type":"temporary"})");
  return request;
}

absl::StatusOr<std::vector<ClearKeyEntry>> ParseClearKeyLicense(
    std::span<const uint8_t> response) {
  if (!IsCompleteJson(response) || !IsJsonArrayAt("keys", response)) {
    return absl::InvalidArgumentError("ClearKey licence is not a JWK set");
  }
  std::vector<ClearKeyEntry> entries;
  for (size_t index = 0; index <= kMaxClearKeys; ++index) {
    const std::string element = absl::StrCat("keys.", index);
    if (absl::IsNotFound(ReadJsonString(element, response).status())) {
      break;
    }
    if (index == kMaxClearKeys) {
      return absl::InvalidArgumentError("ClearKey licence holds too many keys");
    }
    const std::string prefix = absl::StrCat(element, ".");
    absl::StatusOr<std::string> kty =
        ReadJsonString(absl::StrCat(prefix, "kty"), response);
    absl::StatusOr<std::string> kid =
        ReadJsonString(absl::StrCat(prefix, "kid"), response);
    absl::StatusOr<std::string> k =
        ReadJsonString(absl::StrCat(prefix, "k"), response);
    ClearKeyEntry entry;
    const bool usable = kty.ok() && *kty == "oct" && kid.ok() && k.ok() &&
                        DecodeId(*kid, entry.key_id) && DecodeId(*k, entry.key);
    if (k.ok()) {
      ZeroString(*k);
    }
    if (!usable) {
      return absl::InvalidArgumentError(
          absl::StrCat("ClearKey licence key ", index, " is not usable"));
    }
    entries.push_back(std::move(entry));
  }
  if (entries.empty()) {
    return absl::InvalidArgumentError("ClearKey licence holds no keys");
  }
  return entries;
}

ClearKeyBackend::ClearKeyBackend(
    std::shared_ptr<penumbra::CryptoProvider> crypto)
    : crypto_(std::move(crypto)) {}

ClearKeyBackend::~ClearKeyBackend() = default;

std::string ClearKeyBackend::GetKeySystem() const {
  return std::string(kClearKeySystem);
}

BackendCapabilities ClearKeyBackend::GetCapabilities() const {
  return {.init_data_types = {InitDataType::kCenc, InitDataType::kKeyIds},
          .session_types = {SessionType::kTemporary},
          .content_types = {"video/mp4", "audio/mp4"}};
}

BackendSessionResult ClearKeyBackend::CreateSession(SessionType type) {
  if (type != SessionType::kTemporary) {
    return BackendSessionResult::Failure(
        ClearKeyError(base::ErrorCode::kDrmConfigurationUnsupported,
                      "ClearKey supports temporary sessions only"));
  }
  const std::scoped_lock lock(mutex_);
  std::string id = absl::StrCat("clearkey-", next_session_++);
  sessions_.emplace(id, Session{});
  return BackendSessionResult::Success(std::move(id));
}

void ClearKeyBackend::GenerateRequest(std::string_view session_id,
                                      InitDataType init_data_type,
                                      std::vector<uint8_t> init_data,
                                      MessageCallback message,
                                      KeyStatusesCallback key_statuses,
                                      CompletionCallback done) {
  static_cast<void>(key_statuses);
  {
    const std::scoped_lock lock(mutex_);
    if (!sessions_.contains(session_id)) {
      done(OperationResult::Failure(
          ClearKeyError(base::ErrorCode::kDrmSessionInvalidState,
                        "ClearKey session does not exist")));
      return;
    }
  }
  const absl::StatusOr<std::vector<ClearKeyId>> ids =
      ClearKeyIdsFromInitData(init_data_type, init_data);
  if (!ids.ok()) {
    done(OperationResult::Failure(
        ClearKeyError(base::ErrorCode::kDrmConfigurationUnsupported,
                      std::string(ids.status().message()))));
    return;
  }
  const std::string request = ClearKeyLicenseRequest(*ids);
  message({.type = MessageType::kLicenseRequest,
           .message = std::vector<uint8_t>(request.begin(), request.end())});
  done(OperationResult::Success());
}

void ClearKeyBackend::Update(std::string_view session_id,
                             std::vector<uint8_t> response,
                             KeyStatusesCallback key_statuses,
                             CompletionCallback done) {
  absl::StatusOr<std::vector<ClearKeyEntry>> entries =
      ParseClearKeyLicense(response);
  SecureZero(response);
  if (!entries.ok()) {
    done(OperationResult::Failure(
        ClearKeyError(base::ErrorCode::kDrmLicenseResponseInvalid,
                      std::string(entries.status().message()))));
    return;
  }
  if (crypto_ == nullptr) {
    done(OperationResult::Failure(
        ClearKeyError(base::ErrorCode::kDrmConfigurationUnsupported,
                      "the port has no AES cipher for ClearKey")));
    return;
  }
  std::vector<std::pair<ClearKeyId, std::unique_ptr<penumbra::Aes128Cipher>>>
      ciphers;
  for (const ClearKeyEntry& entry : *entries) {
    std::unique_ptr<penumbra::Aes128Cipher> cipher =
        crypto_->CreateAes128Cipher(entry.key);
    if (cipher == nullptr) {
      done(OperationResult::Failure(
          ClearKeyError(base::ErrorCode::kDrmConfigurationUnsupported,
                        "the port has no AES cipher for ClearKey")));
      return;
    }
    ciphers.emplace_back(entry.key_id, std::move(cipher));
  }
  entries->clear();
  std::vector<KeyInformation> statuses;
  {
    const std::scoped_lock lock(mutex_);
    const auto session = sessions_.find(session_id);
    if (session == sessions_.end()) {
      done(OperationResult::Failure(
          ClearKeyError(base::ErrorCode::kDrmSessionInvalidState,
                        "ClearKey session does not exist")));
      return;
    }
    for (auto& [key_id, cipher] : ciphers) {
      ciphers_[key_id] = std::move(cipher);
      AddUnique(session->second.keys, key_id);
    }
    for (const ClearKeyId& key_id : session->second.keys) {
      statuses.push_back({.key_id = {key_id.begin(), key_id.end()},
                          .status = KeyStatus::kUsable});
    }
  }
  key_statuses(std::move(statuses));
  done(OperationResult::Success());
}

void ClearKeyBackend::Close(std::string_view session_id,
                            CompletionCallback done) {
  DestroySession(session_id);
  done(OperationResult::Success());
}

void ClearKeyBackend::DestroySession(std::string_view session_id) {
  const std::scoped_lock lock(mutex_);
  const auto session = sessions_.find(session_id);
  if (session == sessions_.end()) {
    return;
  }
  const Session released = std::move(session->second);
  sessions_.erase(session);
  ReleaseKeysLocked(released);
}

void ClearKeyBackend::ReleaseKeysLocked(const Session& session) {
  for (const ClearKeyId& key_id : session.keys) {
    const bool shared =
        std::ranges::any_of(sessions_, [&key_id](const auto& other) {
          return std::ranges::find(other.second.keys, key_id) !=
                 other.second.keys.end();
        });
    if (!shared) {
      ciphers_.erase(key_id);
    }
  }
}

bool ClearKeyBackend::HasKey(const ClearKeyId& key_id) const {
  const std::scoped_lock lock(mutex_);
  return ciphers_.contains(key_id);
}

absl::Status ClearKeyBackend::Decrypt(const penumbra::EncryptionInfo& info,
                                      std::span<uint8_t> sample) {
  const std::scoped_lock lock(mutex_);
  const auto cipher = ciphers_.find(info.key_id);
  if (cipher == ciphers_.end()) {
    return absl::NotFoundError("no usable ClearKey key for the sample");
  }
  return DecryptSample(info, *cipher->second, sample);
}

}
