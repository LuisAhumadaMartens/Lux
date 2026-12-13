#include "umbra/demux/decode_time_deriver.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::demux {
namespace {

std::vector<std::int64_t> Derive(DecodeTimeDeriver& deriver,
                                 const std::vector<std::int64_t>& pts,
                                 std::int64_t duration) {
  std::vector<std::int64_t> decode;
  decode.reserve(pts.size());
  for (const std::int64_t value : pts) {
    decode.push_back(deriver.Next(value, duration));
  }
  return decode;
}

TEST(DecodeTimeDeriverTest, WithoutReorderingDecodeTimeEqualsPresentationTime) {
  DecodeTimeDeriver deriver(0);
  EXPECT_EQ(Derive(deriver, {0, 40, 80, 120}, 40),
            (std::vector<std::int64_t>{0, 40, 80, 120}));
}

TEST(DecodeTimeDeriverTest, OneFrameOfReorderingShiftsTheStartBackOneFrame) {
  DecodeTimeDeriver deriver(1);
  EXPECT_EQ(Derive(deriver, {0, 120, 40, 80, 240, 160, 200}, 40),
            (std::vector<std::int64_t>{-40, 0, 40, 80, 120, 160, 200}));
}

TEST(DecodeTimeDeriverTest, DeeperReorderingKeepsDecodeTimeBelowPresentation) {
  DecodeTimeDeriver deriver(2);
  const std::vector<std::int64_t> pts = {0,   160, 80,  40, 120,
                                         320, 240, 200, 280};
  const std::vector<std::int64_t> decode = Derive(deriver, pts, 40);
  EXPECT_EQ(decode, (std::vector<std::int64_t>{-80, -40, 0, 40, 80, 120, 160,
                                               200, 240}));
  for (std::size_t index = 0; index < pts.size(); ++index) {
    EXPECT_LE(decode[index], pts[index]) << index;
  }
}

TEST(DecodeTimeDeriverTest,
     DecodeTimeNeverGoesBackwardsWhenTheDepthIsTooSmall) {
  DecodeTimeDeriver deriver(1);
  const std::vector<std::int64_t> decode =
      Derive(deriver, {0, 200, 40, 80, 120, 160}, 40);
  for (std::size_t index = 1; index < decode.size(); ++index) {
    EXPECT_GE(decode[index], decode[index - 1]) << index;
  }
}

TEST(DecodeTimeDeriverTest, UnknownDurationLeavesTheLeadInAtTheFirstTimestamp) {
  DecodeTimeDeriver deriver(1);
  EXPECT_EQ(deriver.Next(100, std::nullopt), 100);
  EXPECT_EQ(deriver.Next(300, std::nullopt), 100);
  EXPECT_EQ(deriver.Next(200, std::nullopt), 200);
}

TEST(DecodeTimeDeriverTest, ResetStartsANewSequence) {
  DecodeTimeDeriver deriver(1);
  EXPECT_EQ(Derive(deriver, {0, 80, 40}, 40),
            (std::vector<std::int64_t>{-40, 0, 40}));
  deriver.Reset();
  EXPECT_EQ(Derive(deriver, {1000, 1080, 1040}, 40),
            (std::vector<std::int64_t>{960, 1000, 1040}));
}

TEST(DecodeTimeDeriverTest, HugeDurationsDoNotOverflowTheLeadIn) {
  DecodeTimeDeriver deriver(16);
  const std::int64_t huge = std::int64_t{1} << 62;
  EXPECT_EQ(deriver.Next(5, huge), 5);
}

}
}
