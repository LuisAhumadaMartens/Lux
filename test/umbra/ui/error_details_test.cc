#include <array>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "harness.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/status.h"
#include "umbra/base/url_redactor.h"
#include "umbra/ui/error_facts.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"
#include "umbra/ui/view_model_json.h"

namespace umbra::ui {
namespace {

constexpr std::string_view kSecretUrl =
    "https://alice:hunter2@cdn.example.com:8443/private/master.m3u8"
    "?token=topsecret#frag";

constexpr std::array<std::string_view, 7> kSecrets = {
    "alice", "hunter2", "private", "master", "topsecret", "token", "frag"};

ErrorFacts FactsFor(std::map<std::string, std::string> context) {
  const base::UrlRedactor redactor;
  const absl::Status status = base::MakeError(
      base::ErrorCode::kNetworkServerError, redactor, std::move(context));
  const auto detail = base::GetErrorDetail(status);
  EXPECT_TRUE(detail.ok() && detail->has_value());
  return ErrorFactsOf(**detail);
}

ErrorFacts BusyFacts() {
  return FactsFor({{"url", std::string(kSecretUrl)},
                   {"http_status", "503"},
                   {"attempts", "3"},
                   {"attempt_limit", "3"}});
}

PlaybackFailed Busy(ErrorFacts facts = BusyFacts()) {
  return PlaybackFailed{.code = base::ErrorCode::kNetworkServerError,
                        .facts = std::move(facts)};
}

UiConfig Offering(bool on = true) {
  UiConfig config;
  config.error_details = on;
  return config;
}

void ExpectNoSecret(std::string_view text) {
  for (const std::string_view secret : kSecrets) {
    EXPECT_EQ(text.find(secret), std::string_view::npos)
        << secret << " in " << text;
  }
}

TEST(ErrorDetails, NoPathQueryOrTokenReachesTheRows) {
  Harness harness(Offering());
  harness.Prepare(true);
  harness.Send(Busy());
  harness.Send(Intent{ToggleErrorDetails{}});

  const auto snapshot = harness.Snapshot();
  ASSERT_TRUE(snapshot->modes.error.has_value());
  ASSERT_TRUE(snapshot->modes.error->details.has_value());
  const ErrorDetails& details = *snapshot->modes.error->details;
  EXPECT_TRUE(details.open);
  const std::vector<ErrorRow> expected = {
      {.label_key = "error.detail.name", .value = "NetworkServerError"},
      {.label_key = "error.detail.reason",
       .value = "Server is temporarily unable to serve the request"},
      {.label_key = "error.detail.server_reply", .value = "503"},
      {.label_key = "error.detail.server", .value = "cdn.example.com:8443"},
      {.label_key = "error.detail.attempts", .value = "3", .limit = 3}};
  EXPECT_EQ(details.rows, expected);
  for (const ErrorRow& row : details.rows) {
    ExpectNoSecret(row.value);
  }
  ExpectNoSecret(SectionToJson(*snapshot, Section::kModes));
}

TEST(ErrorDetails, TakesTheOriginOnlyFromAnUnredactedAddress) {
  const std::map<std::string, std::string> cases = {
      {"https://cdn.example.com/a/b?c=d", "cdn.example.com"},
      {"https://cdn.example.com:443", "cdn.example.com"},
      {"http://cdn.example.com:80/x", "cdn.example.com"},
      {"http://cdn.example.com:443/x", "cdn.example.com:443"},
      {"https://user:secret@host.test/path", "host.test"},
      {"https://[2001:db8::1]:8443/x", "[2001:db8::1]:8443"},
      {"https://host.test\\secret", "host.test"},
      {"https://host.test#secret", "host.test"},
      {"https://ho%73t.test/", ""},
      {"file:///Users/name/video.mp4", ""},
      {"/relative/path?token=1", ""},
      {"[redacted-url] [url:0123456789abcdef]", ""},
      {"https:///nohost", ""}};
  for (const auto& [url, server] : cases) {
    const base::ErrorDetail detail{base::ErrorCode::kNetworkTimeout,
                                   base::ErrorCategory::kNetwork,
                                   base::ErrorSeverity::kFatal,
                                   true,
                                   {{"url", url}},
                                   nullptr};
    EXPECT_EQ(ErrorFactsOf(detail).server, server) << url;
  }
}

TEST(ErrorDetails, KeepsOnlyWellFormedRecordedValues) {
  EXPECT_TRUE(FactsFor({{"reason", "https://host/secret?token=1"},
                        {"cause", "secret"},
                        {"http_status", "0"},
                        {"attempts", "0"},
                        {"attempt_limit", "3"},
                        {"codec", "avc1/../secret"}})
                  .empty());
  EXPECT_EQ(FactsFor({{"http_status", "99999"}}).server_reply, 0);
  EXPECT_EQ(FactsFor({{"attempts", "2"}, {"attempt_limit", "1"}}).attempt_limit,
            0);
  EXPECT_EQ(FactsFor({{"codec", "av01.0.12M.10, mp4a.40.2"}}).codec,
            "av01.0.12M.10, mp4a.40.2");
  EXPECT_TRUE(FactsFor({{"codec", std::string(65, 'a')}}).empty());
}

TEST(ErrorDetails, ReadsWhatACauseRecorded) {
  const base::ErrorDetail outer{
      base::ErrorCode::kNetworkTimeout,
      base::ErrorCategory::kNetwork,
      base::ErrorSeverity::kFatal,
      true,
      {{"attempts", "3"}},
      std::make_shared<const base::ErrorDetail>(
          base::ErrorCode::kNetworkServerError, base::ErrorCategory::kNetwork,
          base::ErrorSeverity::kRecoverable, true,
          std::map<std::string, std::string>{{"http_status", "503"}}, nullptr)};
  const ErrorFacts facts = ErrorFactsOf(outer);
  EXPECT_EQ(facts.attempts, 3);
  EXPECT_EQ(facts.server_reply, 503);
}

TEST(ErrorDetails, IsNotOfferedUnlessTheApplicationTurnsItOn) {
  Harness harness;
  harness.Prepare(true);
  harness.Send(Busy());
  harness.Send(Intent{ToggleErrorDetails{}});
  ASSERT_TRUE(harness.Snapshot()->modes.error.has_value());
  EXPECT_FALSE(harness.Snapshot()->modes.error->details.has_value());
  EXPECT_EQ(SectionToJson(*harness.Snapshot(), Section::kModes).find("details"),
            std::string::npos);

  harness.SetConfig(Offering());
  ASSERT_TRUE(harness.Snapshot()->modes.error->details.has_value());
  EXPECT_FALSE(harness.Snapshot()->modes.error->details->open);
}

TEST(ErrorDetails, IsNotOfferedForAnErrorWithNothingRecorded) {
  Harness harness(Offering());
  harness.Prepare(true);
  harness.Send(Busy(ErrorFacts{}));
  harness.Send(Intent{ToggleErrorDetails{}});
  ASSERT_TRUE(harness.Snapshot()->modes.error.has_value());
  EXPECT_FALSE(harness.Snapshot()->modes.error->details.has_value());
}

TEST(ErrorDetails, BackClosesTheDetailsFirst) {
  Harness harness(Offering());
  harness.Prepare(true);
  harness.Send(Busy());
  harness.Send(Intent{ToggleErrorDetails{}});
  ASSERT_TRUE(harness.Snapshot()->modes.error->details->open);
  harness.ClearEffects();

  harness.Send(Intent{Back{}});
  EXPECT_FALSE(harness.Snapshot()->modes.error->details->open);
  EXPECT_TRUE(harness.Effects().empty());

  harness.Send(Intent{ToggleErrorDetails{}});
  harness.Send(LoadStarted{});
  harness.Send(Busy());
  EXPECT_FALSE(harness.Snapshot()->modes.error->details->open);
}

}
}
