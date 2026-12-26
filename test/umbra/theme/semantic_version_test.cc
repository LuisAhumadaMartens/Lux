#include "umbra/theme/semantic_version.h"

#include <array>
#include <compare>
#include <cstddef>
#include <string_view>

#include "gtest/gtest.h"

namespace umbra::theme {
namespace {

constexpr std::array<std::string_view, 14> kAscending = {"0.9.9",
                                                         "1.0.0-1",
                                                         "1.0.0-alpha",
                                                         "1.0.0-alpha.1",
                                                         "1.0.0-alpha.beta",
                                                         "1.0.0-beta",
                                                         "1.0.0-beta.2",
                                                         "1.0.0-beta.11",
                                                         "1.0.0-rc.1",
                                                         "1.0.0",
                                                         "1.0.9",
                                                         "1.0.10",
                                                         "1.10.0",
                                                         "10.0.0"};

TEST(SemanticVersionTest, FollowsThePrecedenceOfSemanticVersioning) {
  for (std::size_t left = 0; left < kAscending.size(); ++left) {
    for (std::size_t right = 0; right < kAscending.size(); ++right) {
      EXPECT_EQ(
          CompareSemanticVersions(kAscending.at(left), kAscending.at(right)),
          left <=> right)
          << kAscending.at(left) << " against " << kAscending.at(right);
    }
  }
}

TEST(SemanticVersionTest, ComparesNumbersTooLargeForAnInteger) {
  EXPECT_EQ(CompareSemanticVersions("99999999999999999999.0.0",
                                    "100000000000000000000.0.0"),
            std::strong_ordering::less);
}

TEST(SemanticVersionTest, KeepsAHyphenInsideAPreReleaseIdentifier) {
  EXPECT_EQ(CompareSemanticVersions("1.0.0-x-y", "1.0.0-x-z"),
            std::strong_ordering::less);
}

}
}
