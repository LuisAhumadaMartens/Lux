#include "umbra/source/protocol_options.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/status.h"
#include "umbra/base/url_redactor.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/setting_types.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"
#include "umbra/source/url.h"

namespace umbra::source {
namespace {

constexpr std::string_view kPassphrase = "correct-horse-battery";

constexpr std::array<std::uint64_t, 2> kRedactorKey = {3, 4};

const base::UrlRedactor& Redactor() {
  static const base::UrlRedactor redactor(kRedactorKey);
  return redactor;
}

absl::StatusOr<ProtocolUrlOptions> Extract(std::string_view text) {
  const absl::StatusOr<UrlReference> url = UrlReference::ParseAbsolute(text);
  EXPECT_TRUE(url.ok());
  return ExtractProtocolUrlOptions(*url, settings::GetRegistry(), Redactor());
}

std::string Everything(const absl::Status& status) {
  std::string text(status.message());
  const auto detail = base::GetErrorDetail(status);
  if (detail.ok() && detail->has_value()) {
    for (const auto& [key, value] : (*detail)->context) {
      absl::StrAppend(&text, key, "=", value, ";");
    }
  }
  return text;
}

TEST(ProtocolOptionsTest, SrtParametersBecomeValidatedSettings) {
  const auto result = Extract(
      "srt://media.test:9000?mode=listener&latency=250&conntimeo=5000"
      "&pbkeylen=32&streamid=%23%21%3A%3Ar%3Dcam");
  ASSERT_TRUE(result.ok()) << result.status();
  EXPECT_EQ(result->url.ToString(), "srt://media.test:9000");
  EXPECT_FALSE(result->passphrase.has_value());
  const std::vector<SourceOption> expected = {
      {.key = "network.srt.mode", .value = std::string("listener")},
      {.key = "network.srt.latency_ms", .value = std::int64_t{250}},
      {.key = "network.srt.connect_timeout_ms", .value = std::int64_t{5000}},
      {.key = "network.srt.pbkeylen", .value = std::string("32")},
      {.key = "network.srt.streamid", .value = std::string("#!::r=cam")},
  };
  EXPECT_EQ(result->options, expected);
}

TEST(ProtocolOptionsTest, ReceiveLatencyAndLatencyShareOneKey) {
  const auto same = Extract("srt://media.test:9000?latency=200&rcvlatency=200");
  ASSERT_TRUE(same.ok());
  ASSERT_EQ(same->options.size(), 1U);
  EXPECT_EQ(same->options[0].key, "network.srt.latency_ms");
  const auto only_receive = Extract("srt://media.test:9000?rcvlatency=90");
  ASSERT_TRUE(only_receive.ok());
  EXPECT_EQ(only_receive->options[0].value, settings::Value(std::int64_t{90}));
  const auto conflict =
      Extract("srt://media.test:9000?latency=200&rcvlatency=300");
  ASSERT_FALSE(conflict.ok());
  EXPECT_EQ(conflict.status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(ProtocolOptionsTest, MicrosecondSpellingIsNotReinterpreted) {
  const auto result = Extract("srt://media.test:9000?latency=120000");
  ASSERT_FALSE(result.ok());
  const auto detail = base::GetErrorDetail(result.status());
  ASSERT_TRUE(detail.ok() && detail->has_value());
  EXPECT_EQ((*detail)->code, base::ErrorCode::kSettingsInvalid);
  EXPECT_EQ((*detail)->context.at("setting"), "network.srt.latency_ms");
}

TEST(ProtocolOptionsTest, InvalidValuesFailBeforeConnecting) {
  for (const std::string_view url : {
           "srt://h:1?mode=sideways",
           "srt://h:1?latency=abc",
           "srt://h:1?latency=1",
           "srt://h:1?conntimeo=-5",
           "srt://h:1?pbkeylen=20",
           "srt://h:1?latency",
       }) {
    const auto result = Extract(url);
    EXPECT_FALSE(result.ok()) << url;
    EXPECT_EQ(result.status().code(), absl::StatusCode::kInvalidArgument)
        << url;
  }
}

TEST(ProtocolOptionsTest, UnknownAndRepeatedParametersAreRejected) {
  const auto unknown = Extract("srt://h:1?peerlatency=100");
  ASSERT_FALSE(unknown.ok());
  EXPECT_NE(Everything(unknown.status()).find("peerlatency"),
            std::string::npos);
  const auto repeated = Extract("srt://h:1?mode=caller&mode=caller");
  ASSERT_FALSE(repeated.ok());
  EXPECT_NE(repeated.status().message().find("more than once"),
            std::string::npos);
}

TEST(ProtocolOptionsTest, PassphraseMovesOutOfTheUrl) {
  const auto result = Extract(absl::StrCat(
      "srt://media.test:9000?passphrase=", kPassphrase, "&latency=200"));
  ASSERT_TRUE(result.ok());
  ASSERT_TRUE(result->passphrase.has_value());
  EXPECT_EQ(*result->passphrase, kPassphrase);
  EXPECT_EQ(result->url.ToString(), "srt://media.test:9000");
  EXPECT_EQ(result->options.size(), 1U);
}

TEST(ProtocolOptionsTest, PassphraseLengthIsChecked) {
  for (const std::string_view url :
       {"srt://h:1?passphrase=short",
        "srt://h:1?passphrase=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}) {
    const auto result = Extract(url);
    ASSERT_FALSE(result.ok()) << url;
    EXPECT_EQ(Everything(result.status()).find("short"), std::string::npos);
    EXPECT_EQ(Everything(result.status()).find("aaaaaaaa"), std::string::npos);
  }
}

TEST(ProtocolOptionsTest, ErrorsNeverEchoTheSecretOrTheStreamId) {
  const auto bad_after_secret =
      Extract(absl::StrCat("srt://h:1?passphrase=", kPassphrase,
                           "&latency=abc&streamid=%23%21%3A%3Au%3Dtopsecret"));
  ASSERT_FALSE(bad_after_secret.ok());
  const std::string text = Everything(bad_after_secret.status());
  EXPECT_EQ(text.find(kPassphrase), std::string::npos);
  const auto bad_stream =
      Extract("srt://h:1?streamid=%23%21%3A%3Au%3Dtopsecret%00&pbkeylen=7");
  ASSERT_FALSE(bad_stream.ok());
  EXPECT_EQ(Everything(bad_stream.status()).find("topsecret"),
            std::string::npos);
  const auto bad_stream_value =
      Extract(absl::StrCat("srt://h:1?streamid=", std::string(600, 'x')));
  ASSERT_FALSE(bad_stream_value.ok());
  EXPECT_EQ(Everything(bad_stream_value.status()).find("xxxxxxxx"),
            std::string::npos);
}

TEST(ProtocolOptionsTest, OtherSchemesKeepTheirQueryUntouched) {
  for (const std::string_view text :
       {"https://cdn.test/a.m3u8?latency=5&passphrase=x",
        "rtsp://cam.test/stream?latency=5",
        "udp://239.0.0.1:1234?mode=caller"}) {
    const auto result = Extract(text);
    ASSERT_TRUE(result.ok()) << text;
    EXPECT_TRUE(result->options.empty());
    EXPECT_FALSE(result->passphrase.has_value());
    EXPECT_EQ(result->url.ToString(),
              UrlReference::ParseAbsolute(text)->ToString());
  }
}

TEST(ProtocolOptionsTest, EmptyAndTrailingSeparatorsAreIgnored) {
  const auto result = Extract("srt://h:1?&mode=caller&");
  ASSERT_TRUE(result.ok());
  EXPECT_EQ(result->options.size(), 1U);
  const auto none = Extract("srt://h:1?");
  ASSERT_TRUE(none.ok());
  EXPECT_TRUE(none->options.empty());
  EXPECT_FALSE(none->url.query.has_value());
}

TEST(ProtocolOptionsTest, StructuredOverridesWinOverUrlParameters) {
  std::vector<SourceOption> from_url = {
      {.key = "network.srt.latency_ms", .value = std::int64_t{200}},
      {.key = "network.srt.mode", .value = std::string("caller")}};
  std::vector<SourceOption> structured = {
      {.key = "network.srt.latency_ms", .value = std::int64_t{500}},
      {.key = "network.srt.pbkeylen", .value = std::string("16")}};
  const std::vector<SourceOption> expected = {
      {.key = "network.srt.latency_ms", .value = std::int64_t{500}},
      {.key = "network.srt.pbkeylen", .value = std::string("16")},
      {.key = "network.srt.mode", .value = std::string("caller")}};
  EXPECT_EQ(CombineSourceOptions(std::move(from_url), std::move(structured)),
            expected);
}

class SrtProvider final : public penumbra::ByteStreamProvider {
 public:
  [[nodiscard]] std::vector<std::string> Schemes() const override {
    return {"srt", "http"};
  }
  absl::StatusOr<std::unique_ptr<penumbra::ByteStream>> Open(
      penumbra::ByteStreamRequest request,
      std::shared_ptr<penumbra::ByteStreamCallbacks> callbacks) override {
    return absl::UnimplementedError(callbacks == nullptr ? "no callbacks"
                                                         : request.url);
  }
};

SourceResolver MakeResolver() {
  auto registry = std::make_shared<SchemeRegistry>();
  EXPECT_TRUE(
      registry->RegisterByteStream(std::make_shared<SrtProvider>()).ok());
  return {std::move(registry),
          std::make_shared<const base::UrlRedactor>(kRedactorKey)};
}

TEST(SourceResolverProtocolOptionsTest, ResolvesSrtOptionsAndCredential) {
  const auto resolved = MakeResolver().Resolve(absl::StrCat(
      "srt://media.test:9000?latency=250&passphrase=", kPassphrase));
  ASSERT_TRUE(resolved.ok()) << resolved.status();
  EXPECT_EQ(resolved->url.ToString(), "srt://media.test:9000");
  ASSERT_EQ(resolved->options.size(), 1U);
  EXPECT_EQ(resolved->options[0].key, "network.srt.latency_ms");
  ASSERT_TRUE(resolved->credential.has_value());
  EXPECT_EQ(resolved->credential->origin, "srt://media.test:9000");
  EXPECT_EQ(resolved->credential->credential.username, "");
  EXPECT_EQ(resolved->credential->credential.password, kPassphrase);
}

TEST(SourceResolverProtocolOptionsTest, InvalidOptionFailsAtResolution) {
  const auto resolved = MakeResolver().Resolve(
      absl::StrCat("srt://media.test:9000?latency=1&passphrase=", kPassphrase));
  ASSERT_FALSE(resolved.ok());
  EXPECT_EQ(Everything(resolved.status()).find(kPassphrase), std::string::npos);
}

TEST(SourceResolverProtocolOptionsTest, UserInformationAndPassphraseConflict) {
  const auto resolved = MakeResolver().Resolve(
      absl::StrCat("srt://user:pw@media.test:9000?passphrase=", kPassphrase));
  ASSERT_FALSE(resolved.ok());
  EXPECT_EQ(Everything(resolved.status()).find(kPassphrase), std::string::npos);
  EXPECT_EQ(Everything(resolved.status()).find("pw"), std::string::npos);
}

TEST(SourceResolverProtocolOptionsTest, HttpQueriesAreNeverParsedAsOptions) {
  const auto resolved =
      MakeResolver().Resolve("http://media.test/a.ts?latency=abc&mode=x");
  ASSERT_TRUE(resolved.ok());
  EXPECT_TRUE(resolved->options.empty());
  EXPECT_EQ(resolved->url.ToString(),
            "http://media.test/a.ts?latency=abc&mode=x");
}

TEST(ProtocolRequestOptionsTest, OnlyOverriddenSettingsForTheSchemeArePassed) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kPortDefault,
                       settings::kNetworkSrtLatencyMs, absl::Milliseconds(500))
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kIntegrator, settings::kNetworkSrtMode,
                       settings::NetworkSrtMode::kListener)
                  .ok());
  ASSERT_TRUE(store
                  .Set(settings::Layer::kUser,
                       settings::kNetworkProtocolJitterBufferMs,
                       absl::Milliseconds(300))
                  .ok());
  const settings::Snapshot snapshot = store.TakeSnapshot();

  EXPECT_EQ(
      ProtocolRequestOptions("srt", settings::GetRegistry(), &snapshot, {}),
      (std::vector<penumbra::ProtocolOption>{
          {.key = "network.srt.mode", .value = "listener"}}));
  EXPECT_EQ(
      ProtocolRequestOptions("rtp", settings::GetRegistry(), &snapshot, {}),
      (std::vector<penumbra::ProtocolOption>{
          {.key = "network.protocol.jitter_buffer_ms", .value = "300"}}));
  EXPECT_EQ(
      ProtocolRequestOptions("rtsp", settings::GetRegistry(), &snapshot, {}),
      (std::vector<penumbra::ProtocolOption>{
          {.key = "network.protocol.jitter_buffer_ms", .value = "300"}}));
  EXPECT_TRUE(
      ProtocolRequestOptions("https", settings::GetRegistry(), &snapshot, {})
          .empty());
  EXPECT_TRUE(
      ProtocolRequestOptions("srt", settings::GetRegistry(), nullptr, {})
          .empty());
}

TEST(ProtocolRequestOptionsTest, UrlOptionsOverrideTheSettings) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  ASSERT_TRUE(store
                  .Set(settings::Layer::kUser, settings::kNetworkSrtLatencyMs,
                       absl::Milliseconds(400))
                  .ok());
  const settings::Snapshot snapshot = store.TakeSnapshot();
  const auto extracted =
      Extract("srt://media.test:9000?latency=250&mode=caller");
  ASSERT_TRUE(extracted.ok()) << extracted.status();

  EXPECT_EQ(ProtocolRequestOptions("srt", settings::GetRegistry(), &snapshot,
                                   extracted->options),
            (std::vector<penumbra::ProtocolOption>{
                {.key = "network.srt.latency_ms", .value = "250"},
                {.key = "network.srt.mode", .value = "caller"}}));
}

}
}
