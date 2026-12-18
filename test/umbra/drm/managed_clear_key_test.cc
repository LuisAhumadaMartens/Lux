#include "umbra/drm/managed_clear_key.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/drm/clear_key.h"
#include "umbra/drm/drm.h"
#include "umbra/drm/license_exchange.h"
#include "umbra/fetch/backoff.h"

namespace umbra::drm {
namespace {

class ZeroJitter final : public fetch::JitterSource {
 public:
  double NextUnit() override { return 0.0; }
};

class CopyCipher final : public penumbra::Aes128Cipher {
 public:
  bool DecryptCtr(std::span<const uint8_t> counter,
                  std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    static_cast<void>(counter);
    std::ranges::copy(input, output.begin());
    return true;
  }
  bool DecryptCbc(std::span<const uint8_t> iv, std::span<const uint8_t> input,
                  std::span<uint8_t> output) override {
    static_cast<void>(iv);
    std::ranges::copy(input, output.begin());
    return true;
  }
};

class CopyProvider final : public penumbra::CryptoProvider {
 public:
  std::unique_ptr<penumbra::Aes128CbcDecryptor> CreateAes128CbcDecryptor(
      std::span<const uint8_t> key, std::span<const uint8_t> iv) override {
    static_cast<void>(key);
    static_cast<void>(iv);
    return nullptr;
  }
  std::unique_ptr<penumbra::Aes128Cipher> CreateAes128Cipher(
      std::span<const uint8_t> key) override {
    return key.size() == 16 ? std::make_unique<CopyCipher>() : nullptr;
  }
};

struct Recorded {
  penumbra::HttpRequest request;
  std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks;
};

class Handle final : public penumbra::HttpRequestHandle {
 public:
  void Cancel() override {}
  absl::Status Pause() override { return absl::OkStatus(); }
  absl::Status Resume() override { return absl::OkStatus(); }
};

class ScriptedTransport final : public penumbra::HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override {
    auto recorded = std::make_shared<Recorded>();
    recorded->request = std::move(request);
    recorded->callbacks = std::move(callbacks);
    requests.push_back(std::move(recorded));
    return std::unique_ptr<penumbra::HttpRequestHandle>(new Handle());
  }
  absl::Status Stop() override { return absl::OkStatus(); }

  void Respond(size_t index, int status, const std::string& body) {
    const auto& callbacks = requests.at(index)->callbacks;
    ASSERT_TRUE(callbacks
                    ->OnResponse({.status = status,
                                  .headers = {},
                                  .protocol = penumbra::HttpProtocol::kHttp2,
                                  .final_url = ""})
                    .ok());
    if (!body.empty()) {
      ASSERT_TRUE(
          callbacks
              ->OnChunk({.data = penumbra::SharedBytes::Copy(
                             std::vector<uint8_t>(body.begin(), body.end())),
                         .arrival_time = absl::ZeroDuration()})
              .ok());
    }
    penumbra::HttpMetrics metrics;
    metrics.status = status;
    ASSERT_TRUE(callbacks->OnComplete(std::move(metrics)).ok());
  }

  [[nodiscard]] std::string BodyOf(size_t index) const {
    const auto bytes = requests.at(index)->request.body.span();
    return {bytes.begin(), bytes.end()};
  }

  std::vector<std::shared_ptr<Recorded>> requests;
};

constexpr ClearKeyId kFirstKey = {1, 1, 1, 1, 1, 1, 1, 1,
                                  1, 1, 1, 1, 1, 1, 1, 1};
constexpr ClearKeyId kSecondKey = {2, 2, 2, 2, 2, 2, 2, 2,
                                   2, 2, 2, 2, 2, 2, 2, 2};

std::string Encoded(const ClearKeyId& bytes) {
  return absl::WebSafeBase64Escape(std::string_view(
      reinterpret_cast<const char*>(bytes.data()), bytes.size()));
}

std::string Licence(const ClearKeyId& key_id) {
  const ClearKeyId key = {9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9};
  return absl::StrCat(R"({"keys":[{"kty":"oct","kid":")", Encoded(key_id),
                      R"(","k":")", Encoded(key), R"("}],"type":"temporary"})");
}

penumbra::EncodedSample Sample(std::optional<ClearKeyId> key_id) {
  penumbra::EncodedSample sample;
  sample.data = penumbra::SharedBytes::Adopt({4, 5, 6, 7});
  if (key_id.has_value()) {
    sample.encryption =
        penumbra::EncryptionInfo{.scheme = penumbra::EncryptionScheme::kCenc,
                                 .key_id = *key_id,
                                 .iv = std::vector<uint8_t>(8, 1),
                                 .subsamples = {},
                                 .pattern = std::nullopt};
  }
  return sample;
}

struct SessionReport {
  std::string session_id;
  std::vector<KeyInformation> statuses;
};

bool HasUsable(const SessionReport& report, const ClearKeyId& key_id) {
  return std::ranges::any_of(
      report.statuses, [&key_id](const KeyInformation& information) {
        return std::ranges::equal(information.key_id, key_id) &&
               information.status == KeyStatus::kUsable;
      });
}

struct Fixture {
  Fixture() {
    runner =
        environment.CreateSequencedTaskRunner(base::TaskPriority::kBackground);
    LicenseExchangeConfig config;
    config.server_url = "https://license.test/clearkey";
    config.timeout = absl::Seconds(5);
    config.backoff = {.max_attempts = 1,
                      .initial_backoff = absl::Milliseconds(100),
                      .max_backoff = absl::Seconds(1)};
    managed = MakeManagedClearKeyDecryptor(
        std::make_shared<CopyProvider>(), transport, runner, std::move(config),
        std::make_shared<ZeroJitter>(),
        {.keys_changed = [this] { ++keys_changed; },
         .failed =
             [this](base::ErrorDetail error) {
               failures.push_back(std::move(error));
             },
         .key_statuses_changed =
             [this](std::string session_id,
                    std::vector<KeyInformation> statuses) {
               status_changes.push_back({.session_id = std::move(session_id),
                                         .statuses = std::move(statuses)});
             },
         .session_updated =
             [this](std::string session_id,
                    std::vector<KeyInformation> statuses) {
               updates.push_back({.session_id = std::move(session_id),
                                  .statuses = std::move(statuses)});
             }});
  }

  base::TestTaskEnvironment environment;
  std::shared_ptr<base::SequencedTaskRunner> runner;
  std::shared_ptr<ScriptedTransport> transport =
      std::make_shared<ScriptedTransport>();
  ManagedClearKeyDecryptor managed;
  int keys_changed = 0;
  std::vector<base::ErrorDetail> failures;
  std::vector<SessionReport> status_changes;
  std::vector<SessionReport> updates;
};

TEST(ManagedClearKeyTest, ClearSamplesAreReadyWithoutALicence) {
  Fixture f;
  EXPECT_TRUE(f.managed.ready(Sample(std::nullopt)));
  f.environment.RunUntilIdle();
  EXPECT_TRUE(f.transport->requests.empty());
}

TEST(ManagedClearKeyTest, RequestsEachKeyOnceAndReleasesSamplesOnTheLicence) {
  Fixture f;
  EXPECT_FALSE(f.managed.ready(Sample(kFirstKey)));
  EXPECT_FALSE(f.managed.ready(Sample(kFirstKey)));
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.transport->requests.size(), 1U);
  EXPECT_NE(f.transport->BodyOf(0).find(Encoded(kFirstKey)), std::string::npos);
  f.transport->Respond(0, 200, Licence(kFirstKey));
  f.environment.RunUntilIdle();
  EXPECT_EQ(f.keys_changed, 1);
  EXPECT_TRUE(f.failures.empty());
  penumbra::EncodedSample sample = Sample(kFirstKey);
  ASSERT_TRUE(f.managed.ready(sample));
  ASSERT_TRUE(f.managed.decrypt(sample).ok());
  EXPECT_FALSE(sample.encryption.has_value());
  EXPECT_FALSE(f.managed.ready(Sample(kSecondKey)));
  f.environment.RunUntilIdle();
  EXPECT_EQ(f.transport->requests.size(), 2U);
}

TEST(ManagedClearKeyTest, ARefusedLicenceIsReportedOnce) {
  Fixture f;
  EXPECT_FALSE(f.managed.ready(Sample(kFirstKey)));
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.transport->requests.size(), 1U);
  f.transport->Respond(0, 403, "");
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.failures.size(), 1U);
  EXPECT_EQ(f.failures[0].category, base::ErrorCategory::kDrm);
  EXPECT_FALSE(f.managed.ready(Sample(kSecondKey)));
  f.environment.RunUntilIdle();
  EXPECT_EQ(f.transport->requests.size(), 1U);
  EXPECT_EQ(f.failures.size(), 1U);
  EXPECT_EQ(f.keys_changed, 0);
}

TEST(ManagedClearKeyTest, ReportsTheSessionUpdateAndItsKeyStatuses) {
  Fixture f;
  EXPECT_FALSE(f.managed.ready(Sample(kFirstKey)));
  f.environment.RunUntilIdle();
  EXPECT_TRUE(f.updates.empty());
  ASSERT_EQ(f.transport->requests.size(), 1U);
  f.transport->Respond(0, 200, Licence(kFirstKey));
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.updates.size(), 1U);
  EXPECT_FALSE(f.updates[0].session_id.empty());
  EXPECT_TRUE(HasUsable(f.updates[0], kFirstKey));
  ASSERT_FALSE(f.status_changes.empty());
  EXPECT_EQ(f.status_changes.back().session_id, f.updates[0].session_id);
  EXPECT_TRUE(HasUsable(f.status_changes.back(), kFirstKey));
  EXPECT_FALSE(f.managed.ready(Sample(kSecondKey)));
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.transport->requests.size(), 2U);
  f.transport->Respond(1, 200, Licence(kSecondKey));
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.updates.size(), 2U);
  EXPECT_NE(f.updates[1].session_id, f.updates[0].session_id);
  EXPECT_TRUE(HasUsable(f.updates[1], kSecondKey));
}

TEST(ManagedClearKeyTest, ARefusedLicenceReportsNoSessionUpdate) {
  Fixture f;
  EXPECT_FALSE(f.managed.ready(Sample(kFirstKey)));
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.transport->requests.size(), 1U);
  f.transport->Respond(0, 403, "");
  f.environment.RunUntilIdle();
  EXPECT_TRUE(f.updates.empty());
  EXPECT_TRUE(f.status_changes.empty());
}

TEST(ManagedClearKeyTest, ALicenceWithoutTheRequestedKeyFails) {
  Fixture f;
  EXPECT_FALSE(f.managed.ready(Sample(kFirstKey)));
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.transport->requests.size(), 1U);
  f.transport->Respond(0, 200, Licence(kSecondKey));
  f.environment.RunUntilIdle();
  ASSERT_EQ(f.failures.size(), 1U);
  EXPECT_EQ(f.failures[0].code, base::ErrorCode::kDrmLicenseResponseInvalid);
  EXPECT_EQ(f.keys_changed, 0);
}

}
}
