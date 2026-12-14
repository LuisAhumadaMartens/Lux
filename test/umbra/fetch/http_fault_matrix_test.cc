#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "fake_network.h"
#include "fetch_test_support.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/shared_bytes.h"
#include "recovery_test_support.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/status.h"
#include "umbra/fetch/fetch_types.h"
#include "umbra/fetch/recovery_ladder.h"
#include "umbra/fetch/segment_fetcher.h"

namespace umbra::fetch::test {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::SizeIs;

enum class Outcome { kRetried, kNotRetried };

struct FaultCase {
  const char* name;
  penumbra::test::HttpScript (*script)();
  Outcome outcome;
  const char* http_status;
  const char* cause;
};

penumbra::HttpChunk Chunk(std::size_t bytes) {
  penumbra::HttpChunk chunk;
  chunk.data =
      penumbra::SharedBytes::Adopt(std::vector<std::uint8_t>(bytes, 1));
  chunk.arrival_time = absl::Milliseconds(160);
  return chunk;
}

penumbra::test::HttpScript Status404() { return ErrorScript(404); }
penumbra::test::HttpScript Status410() { return ErrorScript(410); }
penumbra::test::HttpScript Status500() { return ErrorScript(500); }
penumbra::test::HttpScript Status502() { return ErrorScript(502); }
penumbra::test::HttpScript Status503() { return ErrorScript(503); }
penumbra::test::HttpScript Status504() { return ErrorScript(504); }

penumbra::test::HttpScript DnsFailure() {
  return FailureScript(absl::UnavailableError("could not resolve host"));
}

penumbra::test::HttpScript ConnectionRefused() {
  return FailureScript(absl::UnavailableError("connection refused"));
}

penumbra::test::HttpScript HalfBody() {
  penumbra::test::HttpScript script = ErrorScript(200);
  script.chunks.push_back(Chunk(500));
  script.completion = absl::Milliseconds(160);
  return script;
}

penumbra::test::HttpScript ResetMidBody() {
  penumbra::test::HttpScript script = HalfBody();
  script.failure = absl::UnavailableError("connection reset by peer");
  return script;
}

penumbra::test::HttpScript TruncatedBody() {
  penumbra::test::HttpScript script = HalfBody();
  script.headers = {{.name = "Content-Length", .value = "1000"}};
  script.failure =
      absl::DataLossError("the body ended before its Content-Length");
  return script;
}

penumbra::test::HttpScript EmptyBody() { return ErrorScript(200); }

penumbra::test::HttpScript StallBeforeResponse() {
  penumbra::test::HttpScript script;
  script.status = 0;
  script.stall = true;
  return script;
}

penumbra::test::HttpScript StallAfterHead() {
  penumbra::test::HttpScript script = ErrorScript(200);
  script.stall = true;
  return script;
}

penumbra::test::HttpScript StallMidBody() {
  penumbra::test::HttpScript script = HalfBody();
  script.stall = true;
  return script;
}

const std::array kFaults = {
    FaultCase{.name = "Status404",
              .script = Status404,
              .outcome = Outcome::kNotRetried,
              .http_status = "404",
              .cause = "NOT_FOUND"},
    FaultCase{.name = "Status410",
              .script = Status410,
              .outcome = Outcome::kNotRetried,
              .http_status = "410",
              .cause = "NOT_FOUND"},
    FaultCase{.name = "Status500",
              .script = Status500,
              .outcome = Outcome::kRetried,
              .http_status = "500",
              .cause = "UNAVAILABLE"},
    FaultCase{.name = "Status502",
              .script = Status502,
              .outcome = Outcome::kRetried,
              .http_status = "502",
              .cause = "UNAVAILABLE"},
    FaultCase{.name = "Status503",
              .script = Status503,
              .outcome = Outcome::kRetried,
              .http_status = "503",
              .cause = "UNAVAILABLE"},
    FaultCase{.name = "Status504",
              .script = Status504,
              .outcome = Outcome::kRetried,
              .http_status = "504",
              .cause = "DEADLINE_EXCEEDED"},
    FaultCase{.name = "DnsFailure",
              .script = DnsFailure,
              .outcome = Outcome::kRetried,
              .http_status = "0",
              .cause = "UNAVAILABLE"},
    FaultCase{.name = "ConnectionRefused",
              .script = ConnectionRefused,
              .outcome = Outcome::kRetried,
              .http_status = "0",
              .cause = "UNAVAILABLE"},
    FaultCase{.name = "ResetMidBody",
              .script = ResetMidBody,
              .outcome = Outcome::kRetried,
              .http_status = "0",
              .cause = "UNAVAILABLE"},
    FaultCase{.name = "TruncatedBody",
              .script = TruncatedBody,
              .outcome = Outcome::kRetried,
              .http_status = "0",
              .cause = "DATA_LOSS"},
    FaultCase{.name = "EmptyBody",
              .script = EmptyBody,
              .outcome = Outcome::kRetried,
              .http_status = "0",
              .cause = "DATA_LOSS"},
    FaultCase{.name = "StallBeforeResponse",
              .script = StallBeforeResponse,
              .outcome = Outcome::kRetried,
              .http_status = "0",
              .cause = "DEADLINE_EXCEEDED"},
    FaultCase{.name = "StallAfterHead",
              .script = StallAfterHead,
              .outcome = Outcome::kRetried,
              .http_status = "200",
              .cause = "DEADLINE_EXCEEDED"},
    FaultCase{.name = "StallMidBody",
              .script = StallMidBody,
              .outcome = Outcome::kRetried,
              .http_status = "200",
              .cause = "DEADLINE_EXCEEDED"},
};

constexpr absl::Duration kLongestRun = absl::Seconds(150);

base::ErrorDetail DetailOf(const absl::Status& status) {
  auto detail = base::GetErrorDetail(status);
  EXPECT_TRUE(detail.ok());
  EXPECT_TRUE(detail->has_value());
  return detail.ok() && detail->has_value() ? **detail : base::ErrorDetail{};
}

std::string ContextValue(const base::ErrorDetail& detail,
                         const std::string& key) {
  const auto found = detail.context.find(key);
  return found == detail.context.end() ? std::string() : found->second;
}

std::size_t InFlight(RecoveryFixture& fixture) {
  std::size_t count = 0;
  fixture.Run([&] { count = fixture.fetcher->InFlightRequests(); });
  return count;
}

class HttpFaultMatrixTest : public testing::TestWithParam<FaultCase> {};

TEST_P(HttpFaultMatrixTest, APersistentFaultEndsInATypedNetworkError) {
  const FaultCase& fault = GetParam();
  RecoveryFixture fixture;
  ASSERT_TRUE(fixture.host_a->SetScript(fault.script()).ok());
  fixture.Create();
  fixture.Select(HostTrack("v1", "a"));
  fixture.Advance(kLongestRun);

  ASSERT_THAT(fixture.sink->errors, SizeIs(1));
  const base::ErrorDetail detail = DetailOf(fixture.sink->errors[0]);
  EXPECT_EQ(detail.code, base::ErrorCode::kNetworkRequestFailed);
  EXPECT_EQ(detail.severity, base::ErrorSeverity::kFatal);
  EXPECT_EQ(ContextValue(detail, "http_status"), fault.http_status);
  EXPECT_EQ(ContextValue(detail, "cause"), fault.cause);
  EXPECT_EQ(fixture.transport->TimesMs("init.mp4").size(),
            fault.outcome == Outcome::kRetried ? 4U : 1U);
  EXPECT_THAT(fixture.sink->sequences, IsEmpty());
  EXPECT_EQ(InFlight(fixture), 0U);

  const std::size_t requests = fixture.transport->log.size();
  fixture.Advance(absl::Minutes(2), absl::Seconds(1));
  EXPECT_EQ(fixture.transport->log.size(), requests);
}

TEST_P(HttpFaultMatrixTest, AFaultThatClearsRecoversPlayback) {
  const FaultCase& fault = GetParam();
  RecoveryFixture fixture;
  ASSERT_TRUE(fixture.host_a->SetScript(fault.script()).ok());
  if (fault.outcome == Outcome::kNotRetried) {
    StreamSelection alternative;
    alternative.track = HostTrack("v2", "c");
    alternative.base_url = "https://c.test/manifest";
    fixture.renditions->alternatives.push_back(alternative);
  }
  fixture.Create();
  fixture.Select(HostTrack("v1", "a"));
  fixture.Settle();
  for (int step = 0; step < 400 && fixture.observer->events.empty(); ++step) {
    fixture.Advance(absl::Milliseconds(100));
  }
  ASSERT_FALSE(fixture.observer->events.empty());
  ASSERT_TRUE(fixture.host_a->SetScript(BodyScript()).ok());
  fixture.Advance(kLongestRun);

  EXPECT_THAT(fixture.sink->errors, IsEmpty());
  EXPECT_THAT(fixture.sink->sequences, ElementsAre(0, 1, 2, 3, 4));
  EXPECT_EQ(fixture.sink->ends, 1);
  EXPECT_EQ(InFlight(fixture), 0U);
}

INSTANTIATE_TEST_SUITE_P(Faults, HttpFaultMatrixTest,
                         testing::ValuesIn(kFaults),
                         [](const testing::TestParamInfo<FaultCase>& info) {
                           return std::string(info.param.name);
                         });

TEST(HttpIdleTimeoutTest, TheFirstByteIsAllowedTheConnectTimeoutAsWell) {
  RecoveryFixture fixture;
  ASSERT_TRUE(fixture.host_a->SetScript(StallBeforeResponse()).ok());
  RecoveryConfig recovery;
  recovery.backoff.max_attempts = 0;
  FetchConfig fetch;
  fetch.connect_timeout = absl::Seconds(5);
  fetch.read_timeout = absl::Seconds(7);
  fixture.Create(recovery, fetch);
  fixture.Select(HostTrack("v1", "a"));
  fixture.Settle();
  fixture.env.FastForwardBy(absl::Milliseconds(11999));
  fixture.Settle();
  EXPECT_THAT(fixture.sink->errors, IsEmpty());
  fixture.env.FastForwardBy(absl::Milliseconds(1));
  fixture.Settle();
  ASSERT_THAT(fixture.sink->errors, SizeIs(1));
  EXPECT_EQ(ContextValue(DetailOf(fixture.sink->errors[0]), "cause"),
            "DEADLINE_EXCEEDED");
}

TEST(HttpIdleTimeoutTest, AnEarlyHeadShortensTheFirstDeadline) {
  RecoveryFixture fixture;
  ASSERT_TRUE(fixture.host_a->SetScript(StallAfterHead()).ok());
  RecoveryConfig recovery;
  recovery.backoff.max_attempts = 0;
  FetchConfig fetch;
  fetch.connect_timeout = absl::Seconds(10);
  fetch.read_timeout = absl::Seconds(4);
  fixture.Create(recovery, fetch);
  fixture.Select(HostTrack("v1", "a"));
  fixture.Settle();
  fixture.env.FastForwardBy(absl::Milliseconds(3999));
  fixture.Settle();
  EXPECT_THAT(fixture.sink->errors, IsEmpty());
  fixture.env.FastForwardBy(absl::Milliseconds(1));
  fixture.Settle();
  ASSERT_THAT(fixture.sink->errors, SizeIs(1));
  EXPECT_EQ(ContextValue(DetailOf(fixture.sink->errors[0]), "http_status"),
            "200");
}

TEST(HttpIdleTimeoutTest, EveryResponseByteRestartsTheIdleTimer) {
  RecoveryFixture fixture;
  penumbra::test::HttpScript slow = ErrorScript(200);
  for (int i = 0; i < 3; ++i) {
    slow.chunks.push_back(Chunk(100));
  }
  slow.completion = absl::Milliseconds(160);
  ASSERT_TRUE(fixture.host_a->SetScript(std::move(slow)).ok());
  RecoveryConfig recovery;
  recovery.backoff.max_attempts = 0;
  FetchConfig fetch;
  fetch.read_timeout = absl::Seconds(4);
  fixture.Create(recovery, fetch);
  fixture.Select(HostTrack("v1", "a"));
  for (int step = 0; step < 5; ++step) {
    fixture.env.FastForwardBy(absl::Seconds(3));
    fixture.env.RunUntilIdle();
    fixture.host_a->Pump(2);
    fixture.env.RunUntilIdle();
  }
  EXPECT_THAT(fixture.sink->errors, IsEmpty());
  EXPECT_THAT(fixture.sink->inits, ElementsAre("v1"));
  fixture.env.FastForwardBy(absl::Seconds(14));
  fixture.env.RunUntilIdle();
  ASSERT_THAT(fixture.sink->errors, SizeIs(1));
  EXPECT_EQ(ContextValue(DetailOf(fixture.sink->errors[0]), "cause"),
            "DEADLINE_EXCEEDED");
}

TEST(HttpIdleTimeoutTest, ARejectedReadTimeoutFailsValidation) {
  FetchConfig config;
  config.read_timeout = absl::ZeroDuration();
  EXPECT_EQ(ValidateFetchConfig(config).code(),
            absl::StatusCode::kInvalidArgument);
}

}
}
