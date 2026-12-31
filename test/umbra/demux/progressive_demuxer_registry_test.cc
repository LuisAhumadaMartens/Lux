#include "umbra/demux/progressive_demuxer_registry.h"

#include <memory>
#include <string_view>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "test_support.h"
#include "umbra/source/source_type.h"

namespace umbra::demux::test {
namespace {

TEST(ProgressiveDemuxerRegistryTest, CreatesRegisteredDemuxers) {
  RecordingOutput output;
  const auto mp4 = CreateProgressiveDemuxer(source::SourceType::kMp4, output);
  ASSERT_TRUE(mp4.ok());
  EXPECT_EQ((*mp4)->Type(), source::SourceType::kMp4);

  const auto matroska =
      CreateProgressiveDemuxer(source::SourceType::kMatroska, output);
  ASSERT_TRUE(matroska.ok());
  EXPECT_EQ((*matroska)->Type(), source::SourceType::kMatroska);

  const auto ts = CreateProgressiveDemuxer(source::SourceType::kMpegTs, output);
  ASSERT_TRUE(ts.ok());
  EXPECT_EQ((*ts)->Type(), source::SourceType::kMpegTs);

  const auto flv = CreateProgressiveDemuxer(source::SourceType::kFlv, output);
  ASSERT_TRUE(flv.ok());
  EXPECT_EQ((*flv)->Type(), source::SourceType::kFlv);

  const auto adts = CreateProgressiveDemuxer(source::SourceType::kAdts, output);
  ASSERT_TRUE(adts.ok());
  EXPECT_EQ((*adts)->Type(), source::SourceType::kAdts);

  const auto mp3 = CreateProgressiveDemuxer(source::SourceType::kMp3, output);
  ASSERT_TRUE(mp3.ok());
  EXPECT_EQ((*mp3)->Type(), source::SourceType::kMp3);

  const auto ac3 = CreateProgressiveDemuxer(source::SourceType::kAc3, output);
  ASSERT_TRUE(ac3.ok());
  EXPECT_EQ((*ac3)->Type(), source::SourceType::kAc3);

  const auto eac3 = CreateProgressiveDemuxer(source::SourceType::kEac3, output);
  ASSERT_TRUE(eac3.ok());
  EXPECT_EQ((*eac3)->Type(), source::SourceType::kEac3);
}

TEST(ProgressiveDemuxerRegistryTest, MissingDemuxersReturnUnsupportedStatus) {
  RecordingOutput output;
  for (const source::SourceType type :
       {source::SourceType::kHls, source::SourceType::kDash}) {
    const auto result = CreateProgressiveDemuxer(type, output);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), absl::StatusCode::kUnimplemented);
    EXPECT_NE(result.status().message().find("source not supported"),
              std::string_view::npos);
  }
}

}
}
