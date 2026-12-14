#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <string>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/interface/stream_info.h"
#include "test_support.h"
#include "umbra/demux/mp4_demuxer.h"
#include "umbra/observability/category.h"
#include "umbra/observability/log.h"

namespace umbra::demux::test {
namespace {

constexpr uint8_t kBt709 = 1;
constexpr uint8_t kBt2020 = 9;
constexpr uint8_t kPq = 16;
constexpr uint8_t kHlg = 18;
constexpr uint8_t kBt2020NonConstant = 9;

struct ColourCase {
  const char* file;
  const char* codec_prefix;
  uint8_t primaries;
  uint8_t transfer;
  uint8_t matrix;
  bool static_metadata;
  std::optional<penumbra::DolbyVisionConfig> dolby_vision;
};

void PrintTo(const ColourCase& colour_case, std::ostream* stream) {
  *stream << colour_case.file;
}

Bytes ReadFixture(const std::string& name) {
  std::ifstream stream(std::string(LUX_DEMUX_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

class ColourGoldenTest : public ::testing::TestWithParam<ColourCase> {};

TEST_P(ColourGoldenTest, DescribesColourAndHdrMetadata) {
  const ColourCase& expected = GetParam();
  const Bytes file = ReadFixture(expected.file);
  ASSERT_FALSE(file.empty());
  RecordingOutput output;
  Mp4Demuxer demuxer(output);
  const DriveResult result = DriveBytes(demuxer, file, 1500);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.streams.size(), 1U);
  const penumbra::StreamInfo& stream = output.streams.front();
  EXPECT_EQ(stream.codec_string.rfind(expected.codec_prefix, 0), 0U)
      << stream.codec_string;
  EXPECT_FALSE(output.samples.empty());
  const auto* video = std::get_if<penumbra::VideoInfo>(&stream.format);
  ASSERT_NE(video, nullptr);
  EXPECT_EQ(video->color.primaries, expected.primaries);
  EXPECT_EQ(video->color.transfer, expected.transfer);
  EXPECT_EQ(video->color.matrix, expected.matrix);
  EXPECT_FALSE(video->color.full_range);
  EXPECT_EQ(video->dolby_vision, expected.dolby_vision);
  if (!expected.static_metadata) {
    EXPECT_EQ(video->hdr_static_metadata, penumbra::HdrStaticMetadata{});
    return;
  }
  const penumbra::HdrStaticMetadata& metadata = video->hdr_static_metadata;
  ASSERT_TRUE(metadata.mastering_display.has_value());
  EXPECT_EQ(metadata.mastering_display->display_primaries_x[0], 13250);
  EXPECT_EQ(metadata.mastering_display->display_primaries_y[0], 34500);
  EXPECT_EQ(metadata.mastering_display->display_primaries_x[2], 34000);
  EXPECT_EQ(metadata.mastering_display->white_point_x, 15635);
  EXPECT_EQ(metadata.mastering_display->max_luminance, 10000000U);
  EXPECT_EQ(metadata.mastering_display->min_luminance, 1U);
  EXPECT_EQ(metadata.max_content_light_level, 1000);
  EXPECT_EQ(metadata.max_frame_average_light_level, 400);
}

INSTANTIATE_TEST_SUITE_P(
    Fixtures, ColourGoldenTest,
    ::testing::Values(
        ColourCase{"colour_sdr_bt709.mp4", "avc1.", kBt709, kBt709, kBt709,
                   false, std::nullopt},
        ColourCase{"colour_hdr10.mp4", "hvc1.2.", kBt2020, kPq,
                   kBt2020NonConstant, true, std::nullopt},
        ColourCase{"colour_hdr10_sei.mp4", "hvc1.2.", kBt2020, kPq,
                   kBt2020NonConstant, true, std::nullopt},
        ColourCase{"colour_hlg.mp4", "hvc1.2.", kBt2020, kHlg,
                   kBt2020NonConstant, false, std::nullopt},
        ColourCase{"colour_colr_only.mp4", "avc1.", kBt709, kBt709, kBt709,
                   false, std::nullopt},
        ColourCase{"colour_colr_conflict.mp4", "avc1.", kBt709, kBt709, kBt709,
                   false, std::nullopt},
        ColourCase{
            "colour_dv_p5.mp4", "dvh1.05.06", kBt2020, kPq, kBt2020NonConstant,
            true,
            penumbra::DolbyVisionConfig{
                .profile = 5, .level = 6, .base_layer_compatibility_id = 0}},
        ColourCase{
            "colour_dv_p81.mp4", "hvc1.2.", kBt2020, kPq, kBt2020NonConstant,
            true,
            penumbra::DolbyVisionConfig{
                .profile = 8, .level = 6, .base_layer_compatibility_id = 1}},
        ColourCase{
            "colour_dv_p84.mp4", "hvc1.2.", kBt2020, kHlg, kBt2020NonConstant,
            false,
            penumbra::DolbyVisionConfig{
                .profile = 8, .level = 6, .base_layer_compatibility_id = 4}}));

class WarningSink final : public observability::Sink {
 public:
  void Write(const observability::LogRecord& record) override {
    const std::scoped_lock lock(mutex_);
    if (record.category == observability::Category::kDemux &&
        record.level == observability::Level::kWarning) {
      boxes_.push_back(record.fields.empty()
                           ? std::string()
                           : std::get<std::string>(record.fields[0].value));
    }
  }

  std::vector<std::string> Boxes() {
    const std::scoped_lock lock(mutex_);
    return boxes_;
  }

 private:
  std::mutex mutex_;
  std::vector<std::string> boxes_;
};

std::vector<std::string> DemuxWarnings(const char* file) {
  auto sink = std::make_shared<WarningSink>();
  observability::SetSink(sink);
  RecordingOutput output;
  Mp4Demuxer demuxer(output);
  const DriveResult result = DriveBytes(demuxer, ReadFixture(file), 1500);
  observability::SetSink(nullptr);
  EXPECT_TRUE(result.status.ok()) << result.status;
  return sink->Boxes();
}

TEST(ColourSourceTest, ContainerConflictWarnsAndKeepsTheBitstream) {
  EXPECT_EQ(DemuxWarnings("colour_colr_conflict.mp4"),
            std::vector<std::string>{"colr"});
}

TEST(ColourSourceTest, AgreeingOrGapFillingContainerBoxesDoNotWarn) {
  for (const char* file :
       {"colour_colr_only.mp4", "colour_hdr10.mp4", "colour_dv_p81.mp4"}) {
    EXPECT_TRUE(DemuxWarnings(file).empty()) << file;
  }
}

}
}
