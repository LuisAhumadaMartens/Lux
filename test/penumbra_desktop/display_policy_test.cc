#include "penumbra/desktop/display_policy.h"

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/reference_player/decoder_blocklist.h"
#include "penumbra/reference_player/feature_blocklist.h"

namespace penumbra::desktop {
namespace {

constexpr std::array<FeatureBlocklistEntry, 1> kTable{FeatureBlocklistEntry{
    .feature = BlocklistedFeature::kDisplayRefreshRateMatching,
    .match = {.id = "acme-refresh",
              .decoder = "",
              .codec = "",
              .port = "desktop",
              .os_min = "",
              .os_max = "",
              .device_model = "",
              .gpu_vendor = "acme",
              .gpu_device = "",
              .driver_min = "",
              .driver_max = "2.0",
              .reason = "Refresh switching fails",
              .evidence = "https://example.org/report",
              .since = "0.1.0"}}};

DeviceProfile AcmeDevice(std::string driver) {
  return {.port = "desktop",
          .os_version = "14.0",
          .device_model = "",
          .gpu_vendor = "acme",
          .gpu_device = "1234",
          .driver_version = std::move(driver)};
}

TEST(DisplayPolicyTest, TheShippedTableBlocksNothing) {
  const DisplayPolicy policy(AcmeDevice("1.0"), {});
  EXPECT_EQ(policy.RateMatchBlock(), nullptr);
  EXPECT_EQ(policy.DescribeRateMatchBlock(), "");
  const DisplaySettings display{.rate_match = DisplayRateMatch::kAlways,
                                .hdr_output = HdrOutputMode::kSdr,
                                .tone_mapping = ToneMappingAlgorithm::kClip};
  EXPECT_EQ(policy.Apply(display), display);
}

TEST(DisplayPolicyTest, AMatchingEntryTurnsRateMatchingOffAndKeepsTheRest) {
  const DisplayPolicy policy(AcmeDevice("1.9"), {}, kTable);
  ASSERT_NE(policy.RateMatchBlock(), nullptr);
  EXPECT_EQ(policy.RateMatchBlock()->match.id, "acme-refresh");
  const DisplaySettings applied =
      policy.Apply({.rate_match = DisplayRateMatch::kAlways,
                    .hdr_output = HdrOutputMode::kSdr,
                    .tone_mapping = ToneMappingAlgorithm::kClip});
  EXPECT_EQ(applied.rate_match, DisplayRateMatch::kOff);
  EXPECT_EQ(applied.hdr_output, HdrOutputMode::kSdr);
  EXPECT_EQ(applied.tone_mapping, ToneMappingAlgorithm::kClip);
  EXPECT_EQ(policy
                .Apply({.rate_match = DisplayRateMatch::kSeamless,
                        .hdr_output = HdrOutputMode::kAuto,
                        .tone_mapping = ToneMappingAlgorithm::kBt2390})
                .rate_match,
            DisplayRateMatch::kOff);
}

TEST(DisplayPolicyTest, TheDescriptionNamesTheEntryAndItsReason) {
  const DisplayPolicy policy(AcmeDevice("1.9"), {}, kTable);
  EXPECT_NE(policy.DescribeRateMatchBlock().find("acme-refresh"),
            std::string::npos);
  EXPECT_NE(policy.DescribeRateMatchBlock().find("Refresh switching fails"),
            std::string::npos);
}

TEST(DisplayPolicyTest, ADeviceOutsideTheEntryKeepsRateMatching) {
  const DisplayPolicy newer_driver(AcmeDevice("2.1"), {}, kTable);
  EXPECT_EQ(newer_driver.RateMatchBlock(), nullptr);
  DeviceProfile other = AcmeDevice("1.9");
  other.gpu_vendor = "other";
  const DisplayPolicy other_vendor(other, {}, kTable);
  EXPECT_EQ(other_vendor
                .Apply({.rate_match = DisplayRateMatch::kAlways,
                        .hdr_output = HdrOutputMode::kAuto,
                        .tone_mapping = ToneMappingAlgorithm::kBt2390})
                .rate_match,
            DisplayRateMatch::kAlways);
}

TEST(DisplayPolicyTest, ADeviceThatCannotBeConfirmedKeepsRateMatching) {
  const DisplayPolicy unknown(DeviceProfile{.port = "desktop",
                                            .os_version = "",
                                            .device_model = "",
                                            .gpu_vendor = "",
                                            .gpu_device = "",
                                            .driver_version = ""},
                              {}, kTable);
  EXPECT_EQ(unknown.RateMatchBlock(), nullptr);
}

TEST(DisplayPolicyTest, AnIgnoredEntryNoLongerBlocks) {
  const DisplayPolicy policy(AcmeDevice("1.9"), {"acme-refresh"}, kTable);
  EXPECT_EQ(policy.RateMatchBlock(), nullptr);
  EXPECT_EQ(policy
                .Apply({.rate_match = DisplayRateMatch::kAlways,
                        .hdr_output = HdrOutputMode::kAuto,
                        .tone_mapping = ToneMappingAlgorithm::kBt2390})
                .rate_match,
            DisplayRateMatch::kAlways);
}

TEST(DisplayPolicyTest, AnotherIgnoredEntryDoesNotUnblock) {
  const DisplayPolicy policy(AcmeDevice("1.9"), {"unrelated"}, kTable);
  EXPECT_NE(policy.RateMatchBlock(), nullptr);
}

}
}
