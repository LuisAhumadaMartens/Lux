#include "penumbra/apple/avplayer_error.h"

#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::apple {
namespace {

PortError Map(std::vector<AvPlayerErrorLink> chain, bool started = false) {
  return MapAvPlayerError({.description = "failed", .chain = std::move(chain)},
                          started);
}

TEST(AvPlayerErrorTest, TimeoutsAreNetworkDeadlines) {
  const PortError error = Map({{"NSURLErrorDomain", -1001}});
  EXPECT_EQ(error.status.code(), absl::StatusCode::kDeadlineExceeded);
  EXPECT_EQ(error.category, PortErrorCategory::kNetwork);
  EXPECT_EQ(error.recovery, RecoveryHint::kFatal);
}

TEST(AvPlayerErrorTest, MissingResourcesAreNotFound) {
  EXPECT_EQ(Map({{"NSURLErrorDomain", -1100}}).status.code(),
            absl::StatusCode::kNotFound);
  EXPECT_EQ(Map({{"CoreMediaErrorDomain", -12938}}).status.code(),
            absl::StatusCode::kNotFound);
}

TEST(AvPlayerErrorTest, RefusedAccessIsPermissionOrAuthentication) {
  EXPECT_EQ(Map({{"NSURLErrorDomain", -1013}}).status.code(),
            absl::StatusCode::kUnauthenticated);
  EXPECT_EQ(Map({{"NSURLErrorDomain", -1102}}).status.code(),
            absl::StatusCode::kPermissionDenied);
  EXPECT_EQ(Map({{"CoreMediaErrorDomain", -12660}}).status.code(),
            absl::StatusCode::kPermissionDenied);
}

TEST(AvPlayerErrorTest, OtherNetworkFailuresAreUnavailable) {
  const PortError error = Map({{"NSURLErrorDomain", -1009}});
  EXPECT_EQ(error.status.code(), absl::StatusCode::kUnavailable);
  EXPECT_EQ(error.category, PortErrorCategory::kNetwork);
}

TEST(AvPlayerErrorTest, UnusableMediaIsASourceError) {
  const PortError unsupported = Map({{"AVFoundationErrorDomain", -11828}});
  EXPECT_EQ(unsupported.status.code(), absl::StatusCode::kUnimplemented);
  EXPECT_EQ(unsupported.category, PortErrorCategory::kSource);
  const PortError corrupt = Map({{"AVFoundationErrorDomain", -11821}});
  EXPECT_EQ(corrupt.status.code(), absl::StatusCode::kDataLoss);
  EXPECT_EQ(corrupt.category, PortErrorCategory::kSource);
}

TEST(AvPlayerErrorTest, TheInnermostKnownErrorDecides) {
  const PortError error = Map({{"AVFoundationErrorDomain", -11800},
                               {"NSOSStatusErrorDomain", -12345},
                               {"NSURLErrorDomain", -1001}});
  EXPECT_EQ(error.status.code(), absl::StatusCode::kDeadlineExceeded);
  EXPECT_EQ(error.category, PortErrorCategory::kNetwork);
}

TEST(AvPlayerErrorTest, AnUnknownFailureIsASourceError) {
  const PortError error = Map({{"AVFoundationErrorDomain", -11800}});
  EXPECT_EQ(error.status.code(), absl::StatusCode::kUnknown);
  EXPECT_EQ(error.category, PortErrorCategory::kSource);
  EXPECT_EQ(Map({}).category, PortErrorCategory::kSource);
}

TEST(AvPlayerErrorTest, NetworkFailuresDuringPlaybackAskForARecreate) {
  EXPECT_EQ(Map({{"NSURLErrorDomain", -1005}}, true).recovery,
            RecoveryHint::kRecreate);
  EXPECT_EQ(Map({{"NSURLErrorDomain", -1005}}, false).recovery,
            RecoveryHint::kFatal);
  EXPECT_EQ(Map({{"AVFoundationErrorDomain", -11821}}, true).recovery,
            RecoveryHint::kFatal);
}

TEST(AvPlayerErrorTest, TheMessageNamesTheOutermostError) {
  const PortError error =
      Map({{"AVFoundationErrorDomain", -11828}, {"NSURLErrorDomain", -1100}});
  EXPECT_NE(error.status.message().find("failed"), std::string::npos);
  EXPECT_NE(error.status.message().find("AVFoundationErrorDomain -11828"),
            std::string::npos);
}

}
}
