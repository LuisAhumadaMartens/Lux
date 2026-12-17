#include "drm_session_harness.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_split.h"
#include "event_trace.h"
#include "penumbra/interface/crypto_provider.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/drm/clear_key.h"
#include "umbra/drm/drm.h"

namespace umbra::player::conformance {
namespace {

struct TestKey {
  std::string_view name;
  std::array<uint8_t, 16> key_id;
  std::string_view key_id_base64url;
  std::string_view key_base64url;
};

constexpr std::array<TestKey, 2> kKeys = {{
    {.name = "A",
     .key_id = {0xa7, 0xe6, 0x1c, 0x37, 0x3e, 0x21, 0x90, 0x33, 0xc2, 0x10,
                0x91, 0xfa, 0x60, 0x7b, 0xf3, 0xb8},
     .key_id_base64url = "p-YcNz4hkDPCEJH6YHvzuA",
     .key_base64url = "dqbGXF6nYgRr10mi5jLMuw"},
    {.name = "B",
     .key_id = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99,
                0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff},
     .key_id_base64url = "ABEiM0RVZneImaq7zN3u_w",
     .key_base64url = "AAECAwQFBgcICQoLDA0ODw"},
}};

constexpr std::array<uint8_t, 16> kCommonSystemId = {
    0x10, 0x77, 0xef, 0xec, 0xc0, 0xb2, 0x4d, 0x02,
    0xac, 0xe3, 0x3c, 0x1e, 0x52, 0xe2, 0xfb, 0x4b};

class LifecycleCipher final : public penumbra::Aes128Cipher {
 public:
  bool DecryptCtr(std::span<const uint8_t> counter,
                  std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    static_cast<void>(counter);
    static_cast<void>(input);
    static_cast<void>(output);
    return false;
  }
  bool DecryptCbc(std::span<const uint8_t> iv, std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    static_cast<void>(iv);
    static_cast<void>(input);
    static_cast<void>(output);
    return false;
  }
};

class LifecycleCrypto final : public penumbra::CryptoProvider {
 public:
  std::unique_ptr<penumbra::Aes128CbcDecryptor> CreateAes128CbcDecryptor(
      std::span<const uint8_t> key, std::span<const uint8_t> iv) override {
    static_cast<void>(key);
    static_cast<void>(iv);
    return nullptr;
  }
  std::unique_ptr<penumbra::Aes128Cipher> CreateAes128Cipher(
      std::span<const uint8_t> key) override {
    static_cast<void>(key);
    return std::make_unique<LifecycleCipher>();
  }
};

const TestKey* FindKey(std::string_view name) {
  for (const TestKey& key : kKeys) {
    if (key.name == name) {
      return &key;
    }
  }
  return nullptr;
}

bool ParseInitDataType(std::string_view word, drm::InitDataType& type) {
  if (word == "keyids") {
    type = drm::InitDataType::kKeyIds;
  } else if (word == "cenc") {
    type = drm::InitDataType::kCenc;
  } else if (word == "skd") {
    type = drm::InitDataType::kSkd;
  } else {
    return false;
  }
  return true;
}

bool CollectKeys(std::span<const std::string> names,
                 std::vector<const TestKey*>& keys, std::string& error) {
  if (names.empty()) {
    error = "at least one key name is required";
    return false;
  }
  for (const std::string& name : names) {
    const TestKey* key = FindKey(name);
    if (key == nullptr) {
      error = absl::StrCat("unknown key '", name, "'");
      return false;
    }
    keys.push_back(key);
  }
  return true;
}

void AppendUint32(std::vector<uint8_t>& bytes, uint32_t value) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    bytes.push_back(static_cast<uint8_t>(value >> shift));
  }
}

std::vector<uint8_t> CencInitData(const std::vector<const TestKey*>& keys) {
  std::vector<uint8_t> box;
  const auto size = static_cast<uint32_t>(32 + (16 * keys.size()) + 4);
  AppendUint32(box, size);
  box.insert(box.end(), {'p', 's', 's', 'h', 1, 0, 0, 0});
  box.insert(box.end(), kCommonSystemId.begin(), kCommonSystemId.end());
  AppendUint32(box, static_cast<uint32_t>(keys.size()));
  for (const TestKey* key : keys) {
    box.insert(box.end(), key->key_id.begin(), key->key_id.end());
  }
  AppendUint32(box, 0);
  return box;
}

std::vector<uint8_t> Bytes(std::string_view text) {
  return {text.begin(), text.end()};
}

std::string KeyIdsInitData(const std::vector<const TestKey*>& keys) {
  std::vector<std::string> ids;
  ids.reserve(keys.size());
  for (const TestKey* key : keys) {
    ids.push_back(absl::StrCat("\"", key->key_id_base64url, "\""));
  }
  return absl::StrCat(R"({"kids":[)", absl::StrJoin(ids, ","), "]}");
}

std::string Licence(const std::vector<const TestKey*>& keys) {
  std::vector<std::string> entries;
  entries.reserve(keys.size());
  for (const TestKey* key : keys) {
    entries.push_back(absl::StrCat(R"({"kty":"oct","kid":")",
                                   key->key_id_base64url, R"(","k":")",
                                   key->key_base64url, R"("})"));
  }
  return absl::StrCat(R"({"keys":[)", absl::StrJoin(entries, ","),
                      R"(],"type":"temporary"})");
}

std::string_view MessageName(drm::MessageType type) {
  switch (type) {
    case drm::MessageType::kLicenseRequest:
      return "license-request";
    case drm::MessageType::kLicenseRenewal:
      return "license-renewal";
    case drm::MessageType::kIndividualizationRequest:
      return "individualization-request";
  }
  return "unknown";
}

std::string_view StatusName(drm::KeyStatus status) {
  switch (status) {
    case drm::KeyStatus::kUsable:
      return "usable";
    case drm::KeyStatus::kExpired:
      return "expired";
    case drm::KeyStatus::kReleased:
      return "released";
    case drm::KeyStatus::kOutputRestricted:
      return "output-restricted";
    case drm::KeyStatus::kOutputDownscaled:
      return "output-downscaled";
    case drm::KeyStatus::kStatusPending:
      return "status-pending";
    case drm::KeyStatus::kInternalError:
      return "internal-error";
  }
  return "unknown";
}

std::string StatusList(const std::vector<drm::KeyInformation>& statuses) {
  if (statuses.empty()) {
    return "none";
  }
  std::vector<std::string_view> names;
  names.reserve(statuses.size());
  for (const drm::KeyInformation& information : statuses) {
    names.push_back(StatusName(information.status));
  }
  return absl::StrJoin(names, ",");
}

std::string ResultName(const drm::OperationResult& result) {
  if (result.Succeeded()) {
    return "result:ok";
  }
  switch (result.error->code) {
    case base::ErrorCode::kDrmSessionInvalidState:
      return "result:invalid-state";
    case base::ErrorCode::kDrmConfigurationUnsupported:
      return "result:not-supported";
    case base::ErrorCode::kDrmLicenseResponseInvalid:
      return "result:licence-invalid";
    default:
      return "result:failed";
  }
}

}

DrmSessionHarness::DrmSessionHarness()
    : backend_(std::make_shared<drm::ClearKeyBackend>(
          std::make_shared<LifecycleCrypto>())),
      events_(std::make_shared<std::vector<std::string>>()) {}

bool DrmSessionHarness::RunStep(const TraceStep& step, std::string& error) {
  if (step.action == "request_access") {
    return RequestAccess(step.arguments, error);
  }
  if (step.action == "create_session") {
    return CreateSession(error);
  }
  if (step.action == "generate_request") {
    return GenerateRequest(step.arguments, error);
  }
  if (step.action == "update") {
    return Update(step.arguments, error);
  }
  if (step.action == "close") {
    return Close(error);
  }
  if (step.action == "inspect") {
    return Inspect(error);
  }
  error = absl::StrCat("unknown step '", step.action, "'");
  return false;
}

std::vector<std::string> DrmSessionHarness::Pull() {
  std::vector<std::string> events = std::move(*events_);
  events_->clear();
  return events;
}

bool DrmSessionHarness::RequestAccess(const std::vector<std::string>& arguments,
                                      std::string& error) {
  if (arguments.size() != 2) {
    error = "request_access takes init data types and a content type";
    return false;
  }
  drm::KeySystemConfiguration configuration;
  for (const std::string_view word : absl::StrSplit(arguments[0], ',')) {
    drm::InitDataType type{};
    if (!ParseInitDataType(word, type)) {
      error = absl::StrCat("unknown init data type '", word, "'");
      return false;
    }
    configuration.init_data_types.push_back(type);
  }
  configuration.session_types = {drm::SessionType::kTemporary};
  configuration.content_types = {arguments[1]};
  const drm::AccessResult access = drm::KeySystemAccess::Request(
      std::string(drm::kClearKeySystem), std::move(configuration), backend_);
  if (access.Succeeded()) {
    keys_.emplace(access.access->CreateMediaKeys());
    events_->emplace_back("result:ok");
  } else {
    Record(drm::OperationResult::Failure(*access.error));
  }
  return true;
}

bool DrmSessionHarness::CreateSession(std::string& error) {
  if (!keys_.has_value()) {
    error = "create_session needs a granted request_access first";
    return false;
  }
  drm::SessionCreateResult created =
      keys_->CreateSession(drm::SessionType::kTemporary);
  if (!created.Succeeded()) {
    Record(drm::OperationResult::Failure(*created.error));
    return true;
  }
  session_.emplace(std::move(*created.session));
  const std::weak_ptr<std::vector<std::string>> events = events_;
  session_->SetMessageHandler([events](const drm::MessageEvent& event) {
    if (const auto log = events.lock()) {
      log->push_back(absl::StrCat("message:", MessageName(event.type)));
    }
  });
  session_->SetKeyStatusesHandler(
      [events](const std::vector<drm::KeyInformation>& statuses) {
        if (const auto log = events.lock()) {
          log->push_back(
              absl::StrCat("keystatuseschange:", StatusList(statuses)));
        }
      });
  events_->emplace_back("result:ok");
  return true;
}

bool DrmSessionHarness::GenerateRequest(
    const std::vector<std::string>& arguments, std::string& error) {
  if (!session_.has_value() || arguments.empty()) {
    error = "generate_request needs a session and an init data type";
    return false;
  }
  drm::InitDataType type{};
  if (!ParseInitDataType(arguments[0], type)) {
    error = absl::StrCat("unknown init data type '", arguments[0], "'");
    return false;
  }
  std::vector<const TestKey*> keys;
  if (!CollectKeys(std::span(arguments).subspan(1), keys, error)) {
    return false;
  }
  std::vector<uint8_t> init_data = type == drm::InitDataType::kCenc
                                       ? CencInitData(keys)
                                       : Bytes(KeyIdsInitData(keys));
  session_->GenerateRequest(
      type, std::move(init_data),
      [this](const drm::OperationResult& result) { Record(result); });
  return true;
}

bool DrmSessionHarness::Update(const std::vector<std::string>& arguments,
                               std::string& error) {
  if (!session_.has_value() || arguments.empty()) {
    error = "update needs a session and a response kind";
    return false;
  }
  std::vector<uint8_t> response;
  if (arguments[0] == "licence") {
    std::vector<const TestKey*> keys;
    if (!CollectKeys(std::span(arguments).subspan(1), keys, error)) {
      return false;
    }
    response = Bytes(Licence(keys));
  } else if (arguments[0] == "malformed" && arguments.size() == 1) {
    response = Bytes(R"({"keys":[{"kty":"oct"}]})");
  } else {
    error = "update takes 'licence <keys>' or 'malformed'";
    return false;
  }
  session_->Update(
      std::move(response),
      [this](const drm::OperationResult& result) { Record(result); });
  return true;
}

bool DrmSessionHarness::Close(std::string& error) {
  if (!session_.has_value()) {
    error = "close needs a session";
    return false;
  }
  session_->Close(
      [this](const drm::OperationResult& result) { Record(result); });
  return true;
}

bool DrmSessionHarness::Inspect(std::string& error) {
  if (!session_.has_value()) {
    error = "inspect needs a session";
    return false;
  }
  events_->push_back(absl::StrCat(
      "state:",
      session_->GetState() == drm::SessionState::kClosed ? "closed" : "open"));
  events_->push_back(
      absl::StrCat("statuses:", StatusList(session_->GetKeyStatuses())));
  return true;
}

void DrmSessionHarness::Record(const drm::OperationResult& result) {
  events_->push_back(ResultName(result));
}

}
