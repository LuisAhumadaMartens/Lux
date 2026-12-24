#include "penumbra/android/codec_input.h"

#include <cstdint>
#include <span>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "test_streams.h"
#include "umbra/codec/hevc.h"

namespace penumbra::android {
namespace {

std::vector<uint8_t> Converted(const CodecInputFormat& format,
                               const std::vector<uint8_t>& sample) {
  std::vector<uint8_t> storage;
  std::span<const uint8_t> data;
  const absl::Status status = ConvertCodecInput(format, sample, storage, data);
  EXPECT_TRUE(status.ok()) << status;
  return {data.begin(), data.end()};
}

TEST(CodecInputTest, TurnsLengthPrefixedH264IntoAnnexB) {
  const auto format = DescribeCodecInput(H264Info(640, 360));
  ASSERT_TRUE(format.ok()) << format.status();
  EXPECT_EQ(format->mime, "video/avc");
  EXPECT_EQ(format->nal_length_size, 4U);
  EXPECT_EQ(JoinCodecSpecificData(*format), AnnexBParameterSets());
  EXPECT_EQ(Converted(*format, {0, 0, 0, 2, 0x65, 1}), AnnexBSample(1));
}

TEST(CodecInputTest, PassesAnnexBH264Through) {
  StreamInfo info = H264Info(640, 360);
  info.nal_unit_framing = NalUnitFraming::kAnnexB;
  info.codec_config = SharedBytes::Adopt(AnnexBParameterSets());
  const auto format = DescribeCodecInput(info);
  ASSERT_TRUE(format.ok()) << format.status();
  EXPECT_EQ(format->nal_length_size, 0U);
  ASSERT_EQ(format->codec_specific_data.size(), 1U);
  EXPECT_EQ(format->codec_specific_data[0], AnnexBParameterSets());
  EXPECT_EQ(Converted(*format, AnnexBSample(3)), AnnexBSample(3));
}

TEST(CodecInputTest, JoinsTheHevcParameterSetsInOneBuffer) {
  umbra::codec::HevcConfig config;
  config.profile.profile_idc = 1;
  config.profile.level_idc = 93;
  config.nal_length_size = 4;
  config.arrays = {
      {.array_completeness = true, .nal_unit_type = 32, .units = {{0x40, 1}}},
      {.array_completeness = true, .nal_unit_type = 33, .units = {{0x42, 1}}},
      {.array_completeness = true, .nal_unit_type = 34, .units = {{0x44, 1}}}};
  const auto record = umbra::codec::SerializeHvcC(config);
  ASSERT_TRUE(record.ok()) << record.status();
  StreamInfo info = H264Info(640, 360);
  info.codec = CodecId::kHevc;
  info.codec_config = SharedBytes::Adopt(*record);
  const auto format = DescribeCodecInput(info);
  ASSERT_TRUE(format.ok()) << format.status();
  EXPECT_EQ(format->mime, "video/hevc");
  ASSERT_EQ(format->codec_specific_data.size(), 1U);
  EXPECT_EQ(format->codec_specific_data[0],
            (std::vector<uint8_t>{0, 0, 0, 1, 0x40, 1, 0, 0, 0, 1, 0x42, 1, 0,
                                  0, 0, 1, 0x44, 1}));
}

TEST(CodecInputTest, HandsTheAv1RecordToTheCodecAndLeavesVp9Alone) {
  StreamInfo info = H264Info(640, 360);
  info.codec = CodecId::kAv1;
  info.codec_config = SharedBytes::Adopt({0x81, 4, 0x0c, 0});
  const auto av1 = DescribeCodecInput(info);
  ASSERT_TRUE(av1.ok());
  EXPECT_EQ(av1->mime, "video/av01");
  EXPECT_EQ(av1->nal_length_size, 0U);
  ASSERT_EQ(av1->codec_specific_data.size(), 1U);
  info.codec = CodecId::kVp9;
  const auto vp9 = DescribeCodecInput(info);
  ASSERT_TRUE(vp9.ok());
  EXPECT_EQ(vp9->mime, "video/x-vnd.on2.vp9");
  EXPECT_TRUE(vp9->codec_specific_data.empty());
}

TEST(CodecInputTest, RejectsWhatItCannotDescribe) {
  StreamInfo info = H264Info(640, 360);
  info.codec = CodecId::kAac;
  EXPECT_EQ(DescribeCodecInput(info).status().code(),
            absl::StatusCode::kUnimplemented);
  StreamInfo truncated = H264Info(640, 360);
  truncated.codec_config = SharedBytes::Adopt({1, 0x42});
  EXPECT_FALSE(DescribeCodecInput(truncated).ok());
  StreamInfo unsized = H264Info(640, 360);
  unsized.codec_config = {};
  unsized.nal_length_size = 0;
  EXPECT_FALSE(DescribeCodecInput(unsized).ok());
}

TEST(CodecInputTest, ReportsAShortLengthPrefixedSample) {
  const auto format = DescribeCodecInput(H264Info(640, 360));
  ASSERT_TRUE(format.ok());
  std::vector<uint8_t> storage;
  std::span<const uint8_t> data;
  const std::vector<uint8_t> broken{0, 0, 0, 9, 1};
  EXPECT_EQ(ConvertCodecInput(*format, broken, storage, data).code(),
            absl::StatusCode::kDataLoss);
}

}
}
