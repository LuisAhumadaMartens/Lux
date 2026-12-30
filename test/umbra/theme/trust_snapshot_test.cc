#include "umbra/theme/trust_snapshot.h"

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "gtest/gtest.h"

namespace umbra::theme {
namespace {

using std::chrono::seconds;
using std::chrono::sys_seconds;

std::string Edited(std::string_view from, std::string_view to) {
  std::string text(EmbeddedTrustSnapshotJson());
  const std::size_t found = text.find(from);
  EXPECT_NE(found, std::string::npos) << from;
  if (found != std::string::npos) {
    text.replace(found, from.size(), to);
  }
  return text;
}

TEST(TrustSnapshotTest, TheSnapshotOfTheBuildIsRead) {
  const TrustSnapshotRead read = ReadTrustSnapshot(EmbeddedTrustSnapshotJson());

  ASSERT_TRUE(read.snapshot.has_value()) << read.problem;
  const TrustSnapshot& snapshot = *read.snapshot;
  EXPECT_GE(snapshot.sequence, 0);
  EXPECT_GT(snapshot.issued, sys_seconds{});
  EXPECT_EQ(snapshot.official.issuer,
            "https://token.actions.githubusercontent.com");
  EXPECT_EQ(snapshot.official.workflow, ".github/workflows/release-themes.yml");
  EXPECT_FALSE(snapshot.official.repository_id.empty());
  EXPECT_FALSE(snapshot.official.owner_id.empty());
  EXPECT_EQ(snapshot.official.runner_environment, "github-hosted");
  EXPECT_FALSE(snapshot.official.theme_refs.empty());
  EXPECT_FALSE(snapshot.logs.empty());
  EXPECT_FALSE(snapshot.certificate_logs.empty());
  EXPECT_FALSE(snapshot.certificate_authorities.empty());
  for (const TrustedLog& log : snapshot.logs) {
    EXPECT_FALSE(log.id.empty());
    EXPECT_FALSE(log.public_key.empty());
    EXPECT_FALSE(log.key_details.empty());
  }
  for (const TrustedAuthority& authority : snapshot.certificate_authorities) {
    EXPECT_FALSE(authority.chain.empty());
  }
}

TEST(TrustSnapshotTest, AValidityIsAClosedIntervalThatMayHaveNoEnd) {
  const ValidityPeriod open{.start = sys_seconds{seconds{100}},
                            .end = std::nullopt};
  EXPECT_FALSE(open.Contains(sys_seconds{seconds{99}}));
  EXPECT_TRUE(open.Contains(sys_seconds{seconds{100}}));
  EXPECT_TRUE(open.Contains(sys_seconds{seconds{4102444800}}));

  const ValidityPeriod closed{.start = sys_seconds{seconds{100}},
                              .end = sys_seconds{seconds{200}}};
  EXPECT_TRUE(closed.Contains(sys_seconds{seconds{200}}));
  EXPECT_FALSE(closed.Contains(sys_seconds{seconds{201}}));
}

TEST(TrustSnapshotTest, ATimeIsReadWithOrWithoutAFraction) {
  EXPECT_EQ(ReadTrustTime("1970-01-01T00:00:00Z"), sys_seconds{});
  EXPECT_EQ(ReadTrustTime("2026-06-01T12:00:00Z"),
            sys_seconds{seconds{1780315200}});
  EXPECT_EQ(ReadTrustTime("2026-06-01T12:00:00.000Z"),
            sys_seconds{seconds{1780315200}});
  EXPECT_EQ(ReadTrustTime("2024-02-29T23:59:59Z"),
            sys_seconds{seconds{1709251199}});
  for (const std::string_view text :
       {"", "2026-06-01", "2026-06-01T12:00:00", "2026-06-01T12:00:00+01:00",
        "2026-13-01T12:00:00Z", "2026-02-30T12:00:00Z", "2026-06-01T24:00:00Z",
        "2026-06-01T12:60:00Z", "2026-06-01 12:00:00Z", "2026-06-01T12:00:00.Z",
        "26-06-01T12:00:00Z"}) {
    EXPECT_EQ(ReadTrustTime(text), std::nullopt) << text;
  }
}

TEST(TrustSnapshotTest, ASnapshotThatSaysLessThanItMustIsRefused) {
  for (const std::string& text :
       {std::string(), std::string("[]"), std::string("{}"),
        Edited("application/vnd.cat.lux.trust-snapshot.v1+json",
               "application/vnd.cat.lux.trust-snapshot.v2+json"),
        Edited("\"sequence\": 0", "\"sequence\": -1"),
        Edited("\"sequence\": 0", R"("sequence": "0")"),
        Edited(R"("issuedAt": "2026)", R"("issuedAt": "26)"),
        Edited(R"("issuer": "https://token.actions.githubusercontent.com")",
               R"("issuer": "")"),
        Edited("\"refs/tags/v*\"", "7"),
        Edited("\"themeRefs\": [\n      \"refs/tags/v*\"\n    ]",
               "\"themeRefs\": []"),
        Edited("\"officialIdentity\"", "\"identity\""),
        Edited("\"trustedRoot\"", "\"root\""), Edited("\"tlogs\"", "\"logs\""),
        Edited("\"ctlogs\"", "\"logs\""),
        Edited("\"certificateAuthorities\"", "\"authorities\""),
        Edited(R"("start": "2021-01-12T11:53:27Z")",
               R"("begin": "2021-01-12T11:53:27Z")"),
        Edited(R"("end": "2025-09-04T00:00:00Z")", R"("end": "soon")"),
        Edited(R"("keyDetails": "PKIX_ECDSA_P256_SHA_256")",
               R"("details": "PKIX_ECDSA_P256_SHA_256")"),
        Edited("\"certificates\": [", R"("certificates": [], "other": [)")}) {
    const TrustSnapshotRead read = ReadTrustSnapshot(text);
    EXPECT_FALSE(read.snapshot.has_value()) << text.substr(0, 400);
    EXPECT_FALSE(read.problem.empty());
  }
}

TEST(TrustSnapshotTest, ASnapshotWithRevocationsIsRefusedUntilTheyAreApplied) {
  const TrustSnapshotRead read = ReadTrustSnapshot(
      Edited("\"revocations\": []", R"("revocations": [{"id": "x"}])"));

  EXPECT_FALSE(read.snapshot.has_value());
  EXPECT_NE(read.problem.find("revocations"), std::string::npos)
      << read.problem;
  EXPECT_FALSE(ReadTrustSnapshot(Edited("\"revocations\": [],", "")).snapshot);
}

TEST(TrustSnapshotTest, AnEndOfValidityMayBeNullAndTimestampsMayBeAbsent) {
  const TrustSnapshotRead ended = ReadTrustSnapshot(
      Edited(R"("end": "2025-09-04T00:00:00Z")", "\"end\": null"));
  ASSERT_TRUE(ended.snapshot.has_value()) << ended.problem;

  const TrustSnapshotRead untimed = ReadTrustSnapshot(
      Edited("\"timestampAuthorities\"", "\"otherAuthorities\""));
  ASSERT_TRUE(untimed.snapshot.has_value()) << untimed.problem;
  EXPECT_TRUE(untimed.snapshot->timestamp_authorities.empty());
}

TEST(TrustSnapshotTest, ASnapshotLargerThanTheLimitIsRefused) {
  std::string text(EmbeddedTrustSnapshotJson());
  text.append(kMaxTrustSnapshotBytes, ' ');
  const TrustSnapshotRead read = ReadTrustSnapshot(text);

  EXPECT_FALSE(read.snapshot.has_value());
  EXPECT_FALSE(read.problem.empty());
}

}
}
