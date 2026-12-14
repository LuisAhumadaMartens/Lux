#ifndef UMBRA_DRM_CLEAR_KEY_H_
#define UMBRA_DRM_CLEAR_KEY_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/encryption_info.h"
#include "umbra/drm/drm.h"

namespace umbra::drm {

inline constexpr std::string_view kClearKeySystem = "org.w3.clearkey";
inline constexpr size_t kMaxClearKeyIds = 256;

using ClearKeyId = std::array<uint8_t, 16>;

struct ClearKeyEntry {
  ClearKeyEntry() = default;
  ClearKeyEntry(const ClearKeyEntry&) = delete;
  ClearKeyEntry& operator=(const ClearKeyEntry&) = delete;
  ClearKeyEntry(ClearKeyEntry&& other) noexcept;
  ClearKeyEntry& operator=(ClearKeyEntry&& other) noexcept;
  ~ClearKeyEntry();

  ClearKeyId key_id{};
  std::array<uint8_t, 16> key{};
};

[[nodiscard]] absl::StatusOr<std::vector<ClearKeyId>> ClearKeyIdsFromInitData(
    InitDataType type, std::span<const uint8_t> init_data);

[[nodiscard]] std::string ClearKeyLicenseRequest(
    std::span<const ClearKeyId> key_ids);

[[nodiscard]] absl::StatusOr<std::vector<ClearKeyEntry>> ParseClearKeyLicense(
    std::span<const uint8_t> response);

[[nodiscard]] absl::StatusOr<std::vector<ClearKeyEntry>> ParseLocalClearKeys(
    std::span<const std::string> entries);

class ClearKeyBackend final : public Backend {
 public:
  explicit ClearKeyBackend(std::shared_ptr<penumbra::CryptoProvider> crypto);
  ClearKeyBackend(const ClearKeyBackend&) = delete;
  ClearKeyBackend& operator=(const ClearKeyBackend&) = delete;
  ~ClearKeyBackend() override;

  [[nodiscard]] std::string GetKeySystem() const override;
  [[nodiscard]] BackendCapabilities GetCapabilities() const override;
  [[nodiscard]] BackendSessionResult CreateSession(SessionType type) override;
  void GenerateRequest(std::string_view session_id, InitDataType init_data_type,
                       std::vector<uint8_t> init_data, MessageCallback message,
                       KeyStatusesCallback key_statuses,
                       CompletionCallback done) override;
  void Update(std::string_view session_id, std::vector<uint8_t> response,
              KeyStatusesCallback key_statuses,
              CompletionCallback done) override;
  void Close(std::string_view session_id, CompletionCallback done) override;
  void DestroySession(std::string_view session_id) override;

  [[nodiscard]] absl::Status AddLocalKeys(std::vector<ClearKeyEntry> keys);
  [[nodiscard]] bool HasKey(const ClearKeyId& key_id) const;
  [[nodiscard]] absl::Status Decrypt(const penumbra::EncryptionInfo& info,
                                     std::span<uint8_t> sample);

 private:
  struct Session {
    std::vector<ClearKeyId> keys;
  };

  void ReleaseKeysLocked(const Session& session);

  std::shared_ptr<penumbra::CryptoProvider> crypto_;
  mutable std::mutex mutex_;
  uint64_t next_session_ = 1;
  std::map<std::string, Session, std::less<>> sessions_;
  std::map<ClearKeyId, std::unique_ptr<penumbra::Aes128Cipher>> ciphers_;
  std::vector<ClearKeyId> local_keys_;
};

using EncodedSampleDecryptor =
    std::function<absl::Status(penumbra::EncodedSample& sample)>;

[[nodiscard]] absl::Status DecryptEncodedSample(
    ClearKeyBackend& backend, penumbra::EncodedSample& sample);

[[nodiscard]] EncodedSampleDecryptor MakeLocalClearKeyDecryptor(
    std::span<const std::string> entries,
    std::shared_ptr<penumbra::CryptoProvider> crypto);

}

#endif
