#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "test_support.h"
#include "umbra/demux/demuxer.h"
#include "umbra/demux/mp4_demuxer.h"

namespace umbra::demux::test {
namespace {

constexpr uint32_t kVideoId = 1;
constexpr uint32_t kAudioId = 2;
constexpr size_t kPerFragment = 4;
constexpr size_t kFragments = 6;

TrackSpec Track(uint32_t id, TestCodec codec, size_t sync_interval) {
  TrackSpec track;
  track.id = id;
  track.timescale = 1000;
  track.codec = codec;
  for (size_t index = 0; index < kPerFragment * kFragments; ++index) {
    track.samples.push_back(MakeSample(200 + static_cast<uint32_t>(index), 500,
                                       0, index % sync_interval == 0));
  }
  return track;
}

FragmentedSpec HybridSpec(size_t fragments_in_moov) {
  FragmentedSpec spec;
  spec.tracks = {Track(kVideoId, TestCodec::kAvc, kPerFragment),
                 Track(kAudioId, TestCodec::kAac, 1)};
  spec.samples_per_fragment = kPerFragment;
  spec.fragments = kFragments;
  spec.fragments_in_moov = fragments_in_moov;
  return spec;
}

struct Session {
  explicit Session(const FragmentedSpec& spec)
      : file(BuildFragmented(spec)), demuxer(output) {}

  DriveResult Run() { return DriveBytes(demuxer, file.bytes, 256); }

  void SeekTo(int64_t millis) {
    ASSERT_NE(output.seek_map, nullptr);
    const std::optional<SeekPoint> point = output.seek_map->SeekPointFor(
        penumbra::MediaTime::FromMicroseconds(millis * 1000));
    ASSERT_TRUE(point.has_value());
    const auto offset = demuxer.Seek(point.value_or(SeekPoint{}));
    ASSERT_TRUE(offset.ok()) << offset.status();
    output.samples.clear();
    const DriveResult result = Run();
    ASSERT_TRUE(result.status.ok()) << result.status;
  }

  [[nodiscard]] std::vector<int64_t> Times(uint32_t track_id) const {
    std::vector<int64_t> times;
    for (const penumbra::EncodedSample& sample : output.SamplesOf(track_id)) {
      times.push_back(sample.pts.value);
    }
    return times;
  }

  FragmentedFile file;
  RecordingOutput output;
  Mp4Demuxer demuxer;
};

std::vector<int64_t> Every500(int64_t end_millis) {
  std::vector<int64_t> times;
  for (int64_t time = 0; time < end_millis; time += 500) {
    times.push_back(time);
  }
  return times;
}

void ExpectOneContinuousStream(
    const std::vector<penumbra::EncodedSample>& samples) {
  for (const penumbra::EncodedSample& sample : samples) {
    EXPECT_FALSE(sample.discontinuity);
    EXPECT_EQ(sample.config_change, nullptr);
  }
}

TEST(Mp4HybridTest, TheFragmentsFollowTheSamplesOfTheMovieBox) {
  for (const size_t in_moov : {size_t{1}, size_t{2}}) {
    Session session(HybridSpec(in_moov));
    const DriveResult result = session.Run();
    ASSERT_TRUE(result.status.ok()) << result.status;
    EXPECT_EQ(result.seek_requests, 0U);
    EXPECT_EQ(session.Times(kVideoId), Every500(12000));
    EXPECT_EQ(session.Times(kAudioId), Every500(12000));
    ExpectOneContinuousStream(session.output.samples);
  }
}

TEST(Mp4HybridTest, FragmentsWithoutDecodeTimesContinueFromTheMovieBox) {
  FragmentedSpec spec = HybridSpec(2);
  spec.with_tfdt = false;
  Session session(spec);
  ASSERT_TRUE(session.Run().status.ok());
  EXPECT_EQ(session.Times(kVideoId), Every500(12000));
}

TEST(Mp4HybridTest, AnEditCoveringTheMovieBoxDoesNotTrimTheFragments) {
  FragmentedSpec spec = HybridSpec(1);
  spec.tracks[0].edits = {MakeEdit(2000, 0)};
  Session session(spec);
  ASSERT_TRUE(session.Run().status.ok());
  ASSERT_EQ(session.Times(kVideoId), Every500(12000));
  for (const penumbra::EncodedSample& sample :
       session.output.SamplesOf(kVideoId)) {
    EXPECT_FALSE(sample.trim_end.is_known()) << sample.pts.value;
  }
}

TEST(Mp4HybridTest, TheMovieBoxDurationIsNotTheDurationOfTheFile) {
  Session session(HybridSpec(2));
  ASSERT_TRUE(session.Run().status.ok());
  ASSERT_NE(session.output.seek_map, nullptr);
  EXPECT_FALSE(session.output.seek_map->Duration().is_finite());
}

TEST(Mp4HybridTest, TheMovieExtendsHeaderStatesTheDuration) {
  FragmentedSpec spec = HybridSpec(2);
  spec.fragment_duration = 12000;
  Session session(spec);
  ASSERT_TRUE(session.Run().status.ok());
  ASSERT_NE(session.output.seek_map, nullptr);
  EXPECT_EQ(session.output.seek_map->Duration(),
            penumbra::TimeDelta::FromMicroseconds(12'000'000));
}

TEST(Mp4HybridTest, ASeekPastTheMovieBoxStartsAtAnIndexedFragment) {
  Session session(HybridSpec(1));
  ASSERT_TRUE(session.Run().status.ok());
  ASSERT_NE(session.output.seek_map, nullptr);
  session.SeekTo(9000);
  const std::vector<int64_t> times = session.Times(kVideoId);
  ASSERT_FALSE(times.empty());
  EXPECT_EQ(times.front(), 8000);
  EXPECT_EQ(times.back(), 11500);
}

void ExpectSeeksIntoTheMovieBox(const FragmentedSpec& spec) {
  Session session(spec);
  ASSERT_TRUE(session.Run().status.ok());
  ASSERT_NE(session.output.seek_map, nullptr);
  EXPECT_TRUE(session.output.seek_map->IsSeekable());
  session.SeekTo(0);
  EXPECT_EQ(session.Times(kVideoId), Every500(12000));
  EXPECT_EQ(session.Times(kAudioId), Every500(12000));
  session.SeekTo(2500);
  EXPECT_EQ(session.Times(kVideoId), Every500(12000));
}

TEST(Mp4HybridTest, ASeekReturnsToTheSamplesOfTheMovieBox) {
  ExpectSeeksIntoTheMovieBox(HybridSpec(2));
}

TEST(Mp4HybridTest, ASeekReturnsToTheMovieBoxAheadOfAnIndex) {
  FragmentedSpec spec = HybridSpec(2);
  spec.with_sidx = true;
  ExpectSeeksIntoTheMovieBox(spec);
}

}
}
