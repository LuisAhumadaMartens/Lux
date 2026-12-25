#include "umbra/demux/flv_demuxer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "../codec/fixtures.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "flv_builder.h"
#include "gtest/gtest.h"
#include "mp4_builder.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "test_support.h"
#include "umbra/demux/demuxer.h"

namespace umbra::demux::test {
namespace {

using flv::AacConfigRecord;
using flv::AacFrame;
using flv::AacSequence;
using flv::AmfEcmaArray;
using flv::AmfNumber;
using flv::AmfObject;
using flv::AmfStrictArray;
using flv::AvcConfigRecord;
using flv::AvcFrame;
using flv::AvcSequence;
using flv::Concat;
using flv::Header;
using flv::OnMetaData;
using flv::ScriptTag;

Bytes ReadFixture(const std::string& name) {
  std::ifstream stream(std::string(LUX_DEMUX_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  Bytes bytes;
  bytes.assign(std::istreambuf_iterator<char>(stream),
               std::istreambuf_iterator<char>());
  return bytes;
}

class Harness {
 public:
  explicit Harness(Bytes bytes) : bytes_(std::move(bytes)), demuxer_(output) {}

  void Start(std::optional<uint64_t> size, bool seekable) {
    demuxer_.SetSourceInfo(size, seekable);
  }

  absl::Status Run(size_t chunk, size_t stop_after_samples = SIZE_MAX) {
    for (size_t steps = 0; steps < 1000000; ++steps) {
      const absl::StatusOr<StepResult> step = demuxer_.Step();
      if (!step.ok()) {
        return step.status();
      }
      if (step->kind == StepKind::kEndOfStream) {
        return absl::OkStatus();
      }
      if (output.samples.size() >= stop_after_samples) {
        return absl::OkStatus();
      }
      if (step->kind == StepKind::kSeek) {
        ++seek_requests;
        continue;
      }
      if (step->kind != StepKind::kNeedMoreData) {
        continue;
      }
      const uint64_t offset = demuxer_.NextOffset();
      if (offset >= bytes_.size()) {
        demuxer_.EndOfInput();
        continue;
      }
      const size_t count =
          std::min<size_t>(chunk, bytes_.size() - static_cast<size_t>(offset));
      const auto begin = bytes_.begin() + static_cast<std::ptrdiff_t>(offset);
      bytes_appended += count;
      const absl::Status appended = demuxer_.Append(
          offset, penumbra::SharedBytes::Copy(
                      std::span<const uint8_t>(&*begin, count)));
      if (!appended.ok()) {
        return appended;
      }
    }
    return absl::InternalError("the demuxer did not finish");
  }

  FlvDemuxer& Parser() { return demuxer_; }

  RecordingOutput output;
  size_t seek_requests = 0;
  size_t bytes_appended = 0;

 private:
  Bytes bytes_;
  FlvDemuxer demuxer_;
};

std::vector<int64_t> DtsOf(const RecordingOutput& output, uint32_t track) {
  std::vector<int64_t> values;
  for (const penumbra::EncodedSample& sample : output.SamplesOf(track)) {
    values.push_back(sample.dts.value);
  }
  return values;
}

std::vector<int64_t> PtsOf(const RecordingOutput& output, uint32_t track) {
  std::vector<int64_t> values;
  for (const penumbra::EncodedSample& sample : output.SamplesOf(track)) {
    values.push_back(sample.pts.value);
  }
  return values;
}

Bytes Nal(size_t size) {
  Bytes bytes = {0, 0, 0, static_cast<uint8_t>(size - 4)};
  bytes.resize(size, 0x11);
  return bytes;
}

Bytes SimpleVideoFile(size_t frames, bool declare_audio = false) {
  Bytes file = Header(true, declare_audio);
  const Bytes sequence = AvcSequence(0, AvcConfigRecord());
  file.insert(file.end(), sequence.begin(), sequence.end());
  for (size_t index = 0; index < frames; ++index) {
    const Bytes frame =
        AvcFrame(static_cast<uint32_t>(index * 40), index % 3 == 0, 0, Nal(12));
    file.insert(file.end(), frame.begin(), frame.end());
  }
  return file;
}

TEST(FlvDemuxerTest, DemuxesTheConformanceSample) {
  const Bytes file = ReadFixture("h264_aac.flv");
  ASSERT_FALSE(file.empty());
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(4096).ok());
  const RecordingOutput& output = harness.output;
  ASSERT_EQ(output.streams.size(), 2U);
  const penumbra::StreamInfo& video = output.streams[0];
  EXPECT_EQ(video.track_id, 1U);
  EXPECT_EQ(video.codec, penumbra::CodecId::kH264);
  EXPECT_EQ(video.codec_string.substr(0, 5), "avc1.");
  EXPECT_EQ(video.nal_unit_framing, penumbra::NalUnitFraming::kLengthPrefixed);
  EXPECT_EQ(video.nal_length_size, 4);
  EXPECT_EQ(video.time_base, penumbra::Rational::Of(1, 1000));
  const auto& video_info = std::get<penumbra::VideoInfo>(video.format);
  EXPECT_EQ(video_info.coded_width, 96);
  EXPECT_EQ(video_info.coded_height, 64);
  const penumbra::StreamInfo& audio = output.streams[1];
  EXPECT_EQ(audio.track_id, 2U);
  EXPECT_EQ(audio.codec, penumbra::CodecId::kAac);
  EXPECT_EQ(audio.aac_framing, penumbra::AacFraming::kRaw);
  EXPECT_EQ(std::get<penumbra::AudioInfo>(audio.format).sample_rate, 48000);
  EXPECT_EQ(std::get<penumbra::AudioInfo>(audio.format).channel_count, 2);

  EXPECT_EQ(DtsOf(output, 1), (std::vector<int64_t>{21, 121, 221, 321, 421, 521,
                                                    621, 721, 821, 921}));
  const std::vector<penumbra::EncodedSample> video_samples =
      output.SamplesOf(1);
  for (size_t index = 0; index < video_samples.size(); ++index) {
    EXPECT_EQ(video_samples[index].key_frame, index == 0 || index == 5);
    EXPECT_EQ(video_samples[index].duration,
              (penumbra::Timestamp{
                  .value = 100, .time_base = penumbra::Rational::Of(1, 1000)}));
    EXPECT_EQ(video_samples[index].discontinuity, false);
  }
  const std::vector<penumbra::EncodedSample> audio_samples =
      output.SamplesOf(2);
  ASSERT_EQ(audio_samples.size(), 48U);
  EXPECT_EQ(audio_samples.front().dts.value, 0);
  EXPECT_EQ(audio_samples.back().dts.value, 1002);
  EXPECT_EQ(audio_samples.front().duration,
            (penumbra::Timestamp{
                .value = 1024, .time_base = penumbra::Rational::Of(1, 48000)}));
  EXPECT_TRUE(audio_samples.front().key_frame);

  ASSERT_NE(output.seek_map, nullptr);
  EXPECT_TRUE(output.seek_map->IsSeekable());
  EXPECT_EQ(output.seek_map->Duration().InMicroseconds(), 1021000);
}

TEST(FlvDemuxerTest, ChunkSizeDoesNotChangeTheSamples) {
  const Bytes file = ReadFixture("h264_aac.flv");
  Harness whole(file);
  whole.Start(file.size(), true);
  ASSERT_TRUE(whole.Run(1 << 20).ok());
  for (const size_t chunk : {size_t{1}, size_t{3}, size_t{29}, size_t{1000}}) {
    Harness piecewise(file);
    piecewise.Start(file.size(), true);
    ASSERT_TRUE(piecewise.Run(chunk).ok()) << chunk;
    ASSERT_EQ(piecewise.output.samples.size(), whole.output.samples.size());
    for (size_t index = 0; index < whole.output.samples.size(); ++index) {
      const penumbra::EncodedSample& a = whole.output.samples[index];
      const penumbra::EncodedSample& b = piecewise.output.samples[index];
      EXPECT_EQ(a.track_id, b.track_id);
      EXPECT_EQ(a.dts, b.dts);
      EXPECT_EQ(a.pts, b.pts);
      EXPECT_EQ(a.duration, b.duration);
      EXPECT_EQ(a.key_frame, b.key_frame);
      EXPECT_TRUE(std::ranges::equal(a.data.span(), b.data.span()));
    }
  }
}

TEST(FlvDemuxerTest, AppliesCompositionTimeToThePresentationTime) {
  Bytes file = Header(true, false);
  const std::vector<Bytes> parts = {
      AvcSequence(0, AvcConfigRecord()), AvcFrame(0, true, 80, Nal(12)),
      AvcFrame(40, false, 120, Nal(12)), AvcFrame(80, false, -40, Nal(12)),
      AvcFrame(120, false, 0, Nal(12))};
  const Bytes body = Concat(parts);
  file.insert(file.end(), body.begin(), body.end());
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(DtsOf(harness.output, 1), (std::vector<int64_t>{0, 40, 80, 120}));
  EXPECT_EQ(PtsOf(harness.output, 1), (std::vector<int64_t>{80, 160, 40, 120}));
}

TEST(FlvDemuxerTest, SkipsVideoUntilTheFirstKeyFrame) {
  Bytes file = Header(true, false);
  const std::vector<Bytes> parts = {
      AvcSequence(0, AvcConfigRecord()), AvcFrame(0, false, 0, Nal(12)),
      AvcFrame(40, false, 0, Nal(12)), AvcFrame(80, true, 0, Nal(12)),
      AvcFrame(120, false, 0, Nal(12))};
  const Bytes body = Concat(parts);
  file.insert(file.end(), body.begin(), body.end());
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(DtsOf(harness.output, 1), (std::vector<int64_t>{0, 40}));
}

Bytes VideoFileStartingAt(uint32_t start, size_t frames,
                          const std::vector<Bytes>& preamble) {
  std::vector<Bytes> parts = {Header(true, false)};
  parts.insert(parts.end(), preamble.begin(), preamble.end());
  parts.reserve(parts.size() + frames + 1);
  parts.push_back(AvcSequence(0, AvcConfigRecord()));
  for (size_t index = 0; index < frames; ++index) {
    parts.push_back(AvcFrame(start + static_cast<uint32_t>(index * 40),
                             index % 3 == 0, 0, Nal(12)));
  }
  return Concat(parts);
}

std::vector<int64_t> FortyMillisecondSteps(int64_t from, size_t count) {
  std::vector<int64_t> values;
  values.reserve(count);
  for (size_t index = 0; index < count; ++index) {
    values.push_back(from + static_cast<int64_t>(index * 40));
  }
  return values;
}

TEST(FlvDemuxerTest, CountsALateStartingFileFromZero) {
  const Bytes file = VideoFileStartingAt(100000, 10, {});
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(DtsOf(harness.output, 1), FortyMillisecondSteps(0, 10));
  EXPECT_EQ(PtsOf(harness.output, 1), FortyMillisecondSteps(0, 10));
  ASSERT_NE(harness.output.seek_map, nullptr);
  EXPECT_EQ(harness.output.seek_map->Duration().InMicroseconds(), 360000);

  const auto point = harness.output.seek_map->SeekPointFor(
      penumbra::MediaTime::FromMicroseconds(200000));
  ASSERT_TRUE(point.has_value());
  EXPECT_EQ(point->time.InMicroseconds(), 120000);
  const size_t before = harness.output.samples.size();
  ASSERT_TRUE(harness.Parser().Seek(*point).ok());
  ASSERT_TRUE(harness.Run(64).ok());
  const std::vector<penumbra::EncodedSample> after(
      harness.output.samples.begin() + static_cast<std::ptrdiff_t>(before),
      harness.output.samples.end());
  ASSERT_EQ(after.size(), 7U);
  EXPECT_EQ(after.front().dts.value, 120);
  EXPECT_EQ(after.back().dts.value, 360);
}

TEST(FlvDemuxerTest, ProbesTheDurationOfALateStartingFileAcrossTheWrap) {
  const Bytes file = VideoFileStartingAt(0xffffff60U, 10, {});
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(DtsOf(harness.output, 1), FortyMillisecondSteps(0, 10));
  ASSERT_NE(harness.output.seek_map, nullptr);
  EXPECT_EQ(harness.output.seek_map->Duration().InMicroseconds(), 360000);
}

TEST(FlvDemuxerTest, CountsAStreamThatCannotSeekFromItsFirstFrame) {
  const Bytes file = VideoFileStartingAt(7200000, 4, {});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(harness.output.stream_announcements, 1U);
  EXPECT_EQ(DtsOf(harness.output, 1), FortyMillisecondSteps(0, 4));
}

TEST(FlvDemuxerTest, ResetTakesANewOrigin) {
  const Bytes file = VideoFileStartingAt(100000, 3, {});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  harness.Parser().Reset(0);
  const size_t before = harness.output.samples.size();
  ASSERT_TRUE(harness.Run(64).ok());
  ASSERT_GT(harness.output.samples.size(), before);
  EXPECT_EQ(harness.output.samples[before].dts.value, 0);
}

TEST(FlvDemuxerTest, CountsAKeyframeIndexFromZeroWhateverItsOrigin) {
  const std::vector<std::vector<double>> conventions = {
      {100.0, 100.12}, {0.0, 0.12}, {0.0, 100.0, 100.12}};
  for (const std::vector<double>& times : conventions) {
    SCOPED_TRACE(times.back());
    const auto script = [&times](uint64_t first, uint64_t second) {
      std::vector<double> positions = {static_cast<double>(first),
                                       static_cast<double>(second)};
      if (times.size() == 3) {
        positions.insert(positions.begin(), 13);
      }
      return ScriptTag(
          0,
          OnMetaData(AmfEcmaArray(
              {{"duration", AmfNumber(0.24)},
               {"keyframes",
                AmfObject({{"times", AmfStrictArray(times)},
                           {"filepositions", AmfStrictArray(positions)}})}})));
    };
    const uint64_t first_key = Header(true, false).size() +
                               script(0, 0).size() +
                               AvcSequence(0, AvcConfigRecord()).size();
    const uint64_t second_key =
        first_key + (3 * AvcFrame(0, true, 0, Nal(12)).size());
    const Bytes file =
        VideoFileStartingAt(100000, 6, {script(first_key, second_key)});
    Harness harness(file);
    harness.Start(file.size(), true);
    ASSERT_TRUE(harness.Run(50).ok());
    ASSERT_NE(harness.output.seek_map, nullptr);
    EXPECT_EQ(harness.output.seek_map->Duration().InMicroseconds(), 240000);
    const auto point = harness.output.seek_map->SeekPointFor(
        penumbra::MediaTime::FromMicroseconds(130000));
    ASSERT_TRUE(point.has_value());
    EXPECT_EQ(point->time.InMicroseconds(), 120000);
    EXPECT_EQ(point->byte_offset, second_key);
    const size_t before = harness.output.samples.size();
    ASSERT_TRUE(harness.Parser().Seek(*point).ok());
    ASSERT_TRUE(harness.Run(50).ok());
    const std::vector<penumbra::EncodedSample> after(
        harness.output.samples.begin() + static_cast<std::ptrdiff_t>(before),
        harness.output.samples.end());
    ASSERT_EQ(after.size(), 3U);
    EXPECT_EQ(after.front().dts.value, 120);
    EXPECT_EQ(after.back().dts.value, 200);
  }
}

TEST(FlvDemuxerTest, UnwrapsThirtyTwoBitTimestamps) {
  Bytes file = Header(false, true);
  Bytes body = AacSequence(0xfffffff0U, AacConfigRecord());
  for (uint32_t index = 0; index < 6; ++index) {
    const Bytes frame = AacFrame(0xfffffff0U + (index * 21U), Bytes(8, 1));
    body.insert(body.end(), frame.begin(), frame.end());
  }
  file.insert(file.end(), body.begin(), body.end());
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  const std::vector<int64_t> dts = DtsOf(harness.output, 2);
  ASSERT_EQ(dts.size(), 6U);
  EXPECT_EQ(dts.front(), 0);
  for (size_t index = 1; index < dts.size(); ++index) {
    EXPECT_EQ(dts[index] - dts[index - 1], 21);
  }
  EXPECT_EQ(dts.back(), 105);
}

TEST(FlvDemuxerTest, FlagsATimelineResetAsADiscontinuity) {
  Bytes file = Header(false, true);
  const std::vector<Bytes> parts = {
      AacSequence(0, AacConfigRecord()), AacFrame(500000, Bytes(8, 1)),
      AacFrame(500021, Bytes(8, 1)), AacFrame(0, Bytes(8, 1)),
      AacFrame(21, Bytes(8, 1))};
  const Bytes body = Concat(parts);
  file.insert(file.end(), body.begin(), body.end());
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  const std::vector<penumbra::EncodedSample> samples =
      harness.output.SamplesOf(2);
  ASSERT_EQ(samples.size(), 4U);
  EXPECT_FALSE(samples[1].discontinuity);
  EXPECT_TRUE(samples[2].discontinuity);
  EXPECT_FALSE(samples[3].discontinuity);
  EXPECT_EQ(samples[2].dts.value, 21);
  EXPECT_EQ(samples[3].dts.value, 42);
}

TEST(FlvDemuxerTest, ASourceThatCannotSeekIsLive) {
  const Bytes file = ReadFixture("h264_aac.flv");
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(100).ok());
  ASSERT_NE(harness.output.seek_map, nullptr);
  EXPECT_FALSE(harness.output.seek_map->IsSeekable());
  EXPECT_EQ(harness.output.seek_map->SeekPointFor(penumbra::MediaTime::Zero()),
            std::nullopt);
  EXPECT_EQ(harness.seek_requests, 0U);
}

Bytes PackBits(const std::string& bits) {
  Bytes bytes;
  for (size_t index = 0; index < bits.size(); index += 8) {
    uint8_t value = 0;
    for (size_t bit = 0; bit < 8; ++bit) {
      value = static_cast<uint8_t>(value << 1U);
      if (index + bit < bits.size() && bits[index + bit] == '1') {
        value |= 1U;
      }
    }
    bytes.push_back(value);
  }
  return bytes;
}

std::string Binary(uint32_t value, size_t width) {
  std::string text;
  for (size_t bit = width; bit > 0; --bit) {
    text.push_back(((value >> (bit - 1)) & 1U) != 0 ? '1' : '0');
  }
  return text;
}

Bytes Vp9KeyFrame(uint32_t width, uint32_t height) {
  Bytes frame = {0x82, 0x49, 0x83, 0x42};
  const Bytes size =
      PackBits("0100" + Binary(width - 1, 16) + Binary(height - 1, 16));
  frame.insert(frame.end(), size.begin(), size.end());
  frame.resize(frame.size() + 16, 0x55);
  return frame;
}

TEST(FlvDemuxerTest, UsesTheKeyframeIndexToSeek) {
  const auto build = [](const std::vector<double>& positions) {
    return std::vector<Bytes>{
        Header(true, false),
        ScriptTag(0, OnMetaData(AmfEcmaArray(
                         {{"duration", AmfNumber(0.24)},
                          {"keyframes",
                           AmfObject({{"times", AmfStrictArray({0.0, 0.12})},
                                      {"filepositions",
                                       AmfStrictArray(positions)}})}}))),
        AvcSequence(0, AvcConfigRecord()),
        AvcFrame(0, true, 0, Nal(12)),
        AvcFrame(40, false, 0, Nal(12)),
        AvcFrame(80, false, 0, Nal(12)),
        AvcFrame(120, true, 0, Nal(12)),
        AvcFrame(160, false, 0, Nal(12)),
        AvcFrame(200, false, 0, Nal(12))};
  };
  std::vector<Bytes> parts = build({0, 0});
  const uint64_t first_key =
      parts[0].size() + parts[1].size() + parts[2].size();
  const uint64_t second_key =
      first_key + parts[3].size() + parts[4].size() + parts[5].size();
  parts =
      build({static_cast<double>(first_key), static_cast<double>(second_key)});
  const Bytes file = Concat(parts);
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(50).ok());
  EXPECT_EQ(harness.seek_requests, 0U);
  ASSERT_NE(harness.output.seek_map, nullptr);
  EXPECT_TRUE(harness.output.seek_map->IsSeekable());
  EXPECT_EQ(harness.output.seek_map->Duration().InMicroseconds(), 240000);
  EXPECT_EQ(harness.output.SamplesOf(1).size(), 6U);

  const std::optional<SeekPoint> point = harness.output.seek_map->SeekPointFor(
      penumbra::MediaTime::FromMicroseconds(130000));
  ASSERT_TRUE(point.has_value());
  EXPECT_EQ(point->time.InMicroseconds(), 120000);
  EXPECT_EQ(point->byte_offset, second_key);
  const auto early = harness.output.seek_map->SeekPointFor(
      penumbra::MediaTime::FromMicroseconds(0));
  ASSERT_TRUE(early.has_value());
  EXPECT_EQ(early->byte_offset, first_key);

  const size_t before = harness.output.samples.size();
  const auto offset = harness.Parser().Seek(*point);
  ASSERT_TRUE(offset.ok());
  EXPECT_EQ(*offset, second_key);
  ASSERT_TRUE(harness.Run(50).ok());
  const std::vector<penumbra::EncodedSample> after(
      harness.output.samples.begin() + static_cast<std::ptrdiff_t>(before),
      harness.output.samples.end());
  ASSERT_EQ(after.size(), 3U);
  EXPECT_EQ(after[0].dts.value, 120);
  EXPECT_TRUE(after[0].key_frame);
  EXPECT_TRUE(after[0].discontinuity);
  EXPECT_FALSE(after[1].discontinuity);
  EXPECT_EQ(after[2].dts.value, 200);
}

TEST(FlvDemuxerTest, IgnoresAMalformedKeyframeIndex) {
  const Bytes file = Concat(
      {Header(true, false),
       ScriptTag(0, OnMetaData(AmfEcmaArray(
                        {{"duration", AmfNumber(0.2)},
                         {"keyframes",
                          AmfObject({{"times", AmfStrictArray({0.1, 0.0})},
                                     {"filepositions",
                                      AmfStrictArray({100, 200})}})}}))),
       AvcSequence(0, AvcConfigRecord()), AvcFrame(0, true, 0, Nal(12)),
       AvcFrame(40, false, 0, Nal(12))});
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(64).ok());
  const auto point = harness.output.seek_map->SeekPointFor(
      penumbra::MediaTime::FromMicroseconds(150000));
  ASSERT_TRUE(point.has_value());
  EXPECT_EQ(point->time.InMicroseconds(), 0);
  EXPECT_EQ(harness.output.seek_map->Duration().InMicroseconds(), 200000);
}

TEST(FlvDemuxerTest, ReadsTheDurationFromTheLastTagWhenThereIsNoMetadata) {
  const Bytes file = SimpleVideoFile(10);
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_GE(harness.seek_requests, 3U);
  ASSERT_NE(harness.output.seek_map, nullptr);
  EXPECT_EQ(harness.output.seek_map->Duration().InMicroseconds(), 360000);
  EXPECT_EQ(harness.output.stream_announcements, 1U);
  EXPECT_EQ(
      DtsOf(harness.output, 1),
      (std::vector<int64_t>{0, 40, 80, 120, 160, 200, 240, 280, 320, 360}));
}

TEST(FlvDemuxerTest, ProbingTheTailDoesNotReadTheWholeFile) {
  Bytes file = Header(true, false);
  const Bytes sequence = AvcSequence(0, AvcConfigRecord());
  file.insert(file.end(), sequence.begin(), sequence.end());
  for (uint32_t index = 0; index < 3000; ++index) {
    const Bytes frame = AvcFrame(index * 40, index % 30 == 0, 0, Nal(2000));
    file.insert(file.end(), frame.begin(), frame.end());
  }
  ASSERT_GT(file.size(), 6000000U);
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(4096, 2).ok());
  ASSERT_NE(harness.output.seek_map, nullptr);
  EXPECT_EQ(harness.output.seek_map->Duration().InMicroseconds(), 119960000);
  EXPECT_LT(harness.bytes_appended, 64U * 1024U);
}

TEST(FlvDemuxerTest, SeeksToObservedKeyFramesWithoutAnIndex) {
  const Bytes file = SimpleVideoFile(10);
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(64).ok());
  const auto point = harness.output.seek_map->SeekPointFor(
      penumbra::MediaTime::FromMicroseconds(200000));
  ASSERT_TRUE(point.has_value());
  EXPECT_EQ(point->time.InMicroseconds(), 120000);
  const size_t before = harness.output.samples.size();
  ASSERT_TRUE(harness.Parser().Seek(*point).ok());
  ASSERT_TRUE(harness.Run(64).ok());
  const std::vector<penumbra::EncodedSample> after(
      harness.output.samples.begin() + static_cast<std::ptrdiff_t>(before),
      harness.output.samples.end());
  ASSERT_EQ(after.size(), 7U);
  EXPECT_EQ(after.front().dts.value, 120);
  EXPECT_TRUE(after.front().key_frame);
  EXPECT_TRUE(after.front().discontinuity);
  EXPECT_EQ(after.back().dts.value, 360);
}

TEST(FlvDemuxerTest, SeekRejectsPointsOutsideTheMapAndUnseekableSources) {
  const Bytes file = SimpleVideoFile(4);
  Harness live(file);
  live.Start(std::nullopt, false);
  ASSERT_TRUE(live.Run(64).ok());
  EXPECT_EQ(live.Parser()
                .Seek(SeekPoint{.time = penumbra::MediaTime::Zero(),
                                .byte_offset = 13})
                .status()
                .code(),
            absl::StatusCode::kFailedPrecondition);
  Harness seekable(file);
  seekable.Start(file.size(), true);
  ASSERT_TRUE(seekable.Run(64).ok());
  EXPECT_EQ(seekable.Parser()
                .Seek(SeekPoint{.time = penumbra::MediaTime::Zero(),
                                .byte_offset = 12345})
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(FlvDemuxerTest, ReportsAConfigurationChange) {
  Bytes avcc_second = FromHex(codec::test_data::kAvcC1078);
  const Bytes file =
      Concat({Header(true, false), AvcSequence(0, AvcConfigRecord()),
              AvcFrame(0, true, 0, Nal(12)), AvcFrame(40, false, 0, Nal(12)),
              AvcSequence(80, avcc_second), AvcFrame(80, true, 0, Nal(12)),
              AvcFrame(120, false, 0, Nal(12))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  const std::vector<penumbra::EncodedSample> samples =
      harness.output.SamplesOf(1);
  ASSERT_EQ(samples.size(), 4U);
  EXPECT_EQ(samples[0].config_change, nullptr);
  EXPECT_EQ(samples[1].config_change, nullptr);
  ASSERT_NE(samples[2].config_change, nullptr);
  EXPECT_TRUE(std::ranges::equal(samples[2].config_change->codec_config.span(),
                                 avcc_second));
  EXPECT_EQ(samples[3].config_change, nullptr);
  EXPECT_EQ(harness.output.stream_announcements, 1U);
}

TEST(FlvDemuxerTest, IgnoresAnIdenticalRepeatedConfiguration) {
  const Bytes file = Concat(
      {Header(true, false), AvcSequence(0, AvcConfigRecord()),
       AvcFrame(0, true, 0, Nal(12)), AvcSequence(40, AvcConfigRecord()),
       AvcFrame(40, false, 0, Nal(12)), AvcFrame(80, false, 0, Nal(12))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  for (const penumbra::EncodedSample& sample : harness.output.samples) {
    EXPECT_EQ(sample.config_change, nullptr);
  }
}

TEST(FlvDemuxerTest, DemuxesEnhancedHevc) {
  const Bytes record = FromHex(codec::test_data::kHvcC1080Main);
  const Bytes file =
      Concat({Header(true, false), flv::ExVideoSequence(0, "hvc1", record),
              flv::ExVideoFrame(0, "hvc1", true, 1, 80, Nal(16)),
              flv::ExVideoFrame(40, "hvc1", false, 3, 0, Nal(16)),
              flv::ExVideoFrame(80, "hvc1", false, 1, 0, Nal(16))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  ASSERT_EQ(harness.output.streams.size(), 1U);
  const penumbra::StreamInfo& stream = harness.output.streams[0];
  EXPECT_EQ(stream.codec, penumbra::CodecId::kHevc);
  EXPECT_EQ(stream.codec_string.substr(0, 5), "hvc1.");
  EXPECT_EQ(stream.nal_unit_framing, penumbra::NalUnitFraming::kLengthPrefixed);
  const auto& video = std::get<penumbra::VideoInfo>(stream.format);
  EXPECT_EQ(video.coded_width, 1920);
  EXPECT_EQ(PtsOf(harness.output, 1), (std::vector<int64_t>{80, 40, 80}));
  EXPECT_EQ(harness.output.SamplesOf(1)[0].data.size(), 16U);
}

TEST(FlvDemuxerTest, DemuxesEnhancedAv1WithoutCompositionTime) {
  const Bytes record = FromHex(codec::test_data::kAv1C);
  const Bytes obu = {0x32, 0x04, 1, 2, 3, 4};
  const Bytes file =
      Concat({Header(true, false), flv::ExVideoSequence(0, "av01", record),
              flv::ExVideoFrame(0, "av01", true, 1, 0, obu),
              flv::ExVideoFrame(40, "av01", false, 1, 0, obu)});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  ASSERT_EQ(harness.output.streams.size(), 1U);
  EXPECT_EQ(harness.output.streams[0].codec, penumbra::CodecId::kAv1);
  const std::vector<penumbra::EncodedSample> samples =
      harness.output.SamplesOf(1);
  ASSERT_EQ(samples.size(), 2U);
  EXPECT_TRUE(std::ranges::equal(samples[0].data.span(), obu));
  EXPECT_EQ(samples[1].pts.value, 40);
}

TEST(FlvDemuxerTest, DemuxesEnhancedVp9AndReadsTheFrameSize) {
  const Bytes record = FromHex(codec::test_data::kVpcC);
  const Bytes key = Vp9KeyFrame(320, 240);
  const Bytes file =
      Concat({Header(true, false), flv::ExVideoSequence(0, "vp09", record),
              flv::ExVideoFrame(0, "vp09", true, 1, 0, key),
              flv::ExVideoFrame(40, "vp09", false, 3, 0, Bytes(8, 7))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  ASSERT_EQ(harness.output.streams.size(), 1U);
  const penumbra::StreamInfo& stream = harness.output.streams[0];
  EXPECT_EQ(stream.codec, penumbra::CodecId::kVp9);
  const auto& video = std::get<penumbra::VideoInfo>(stream.format);
  EXPECT_EQ(video.coded_width, 320);
  EXPECT_EQ(video.coded_height, 240);
  EXPECT_EQ(harness.output.SamplesOf(1).size(), 2U);
}

TEST(FlvDemuxerTest, TakesTheFrameSizeFromTheMetadataWhenTheCodecHasNone) {
  const Bytes record = FromHex(codec::test_data::kVpcC);
  const Bytes file = Concat(
      {Header(true, false),
       ScriptTag(0, OnMetaData(AmfEcmaArray({{"width", AmfNumber(640)},
                                             {"height", AmfNumber(360)}}))),
       flv::ExVideoSequence(0, "vp09", record),
       flv::ExVideoFrame(0, "vp09", true, 1, 0, Bytes(8, 7))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  const auto& video =
      std::get<penumbra::VideoInfo>(harness.output.streams[0].format);
  EXPECT_EQ(video.coded_width, 640);
  EXPECT_EQ(video.coded_height, 360);
}

TEST(FlvDemuxerTest, DemuxesEnhancedAac) {
  const Bytes file = Concat({Header(false, true),
                             flv::ExAudioSequence(0, "mp4a", AacConfigRecord()),
                             flv::ExAudioFrame(0, "mp4a", Bytes(8, 1)),
                             flv::ExAudioFrame(21, "mp4a", Bytes(8, 2))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  ASSERT_EQ(harness.output.streams.size(), 1U);
  EXPECT_EQ(harness.output.streams[0].codec, penumbra::CodecId::kAac);
  EXPECT_EQ(harness.output.SamplesOf(2).size(), 2U);
}

TEST(FlvDemuxerTest, DemuxesMp3Audio) {
  const Bytes frame = flv::ValidMp3Frame();
  const Bytes file =
      Concat({Header(false, true), flv::Mp3Frame(0, frame),
              flv::Mp3Frame(26, frame), flv::Mp3Frame(52, frame)});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(100).ok());
  ASSERT_EQ(harness.output.streams.size(), 1U);
  const penumbra::StreamInfo& stream = harness.output.streams[0];
  EXPECT_EQ(stream.codec, penumbra::CodecId::kMp3);
  EXPECT_EQ(std::get<penumbra::AudioInfo>(stream.format).sample_rate, 44100);
  const std::vector<penumbra::EncodedSample> samples =
      harness.output.SamplesOf(2);
  ASSERT_EQ(samples.size(), 3U);
  EXPECT_EQ(samples[0].duration,
            (penumbra::Timestamp{
                .value = 1152, .time_base = penumbra::Rational::Of(1, 44100)}));
  EXPECT_EQ(samples[0].data.size(), frame.size());
}

TEST(FlvDemuxerTest, PlaysTheAudioWhenTheVideoCodecIsUnsupported) {
  const Bytes vp6 = {0x14, 0, 1, 2, 3};
  const Bytes file =
      Concat({Header(true, true), flv::RawVideoTag(0, vp6),
              AacSequence(0, AacConfigRecord()), AacFrame(0, Bytes(8, 1)),
              flv::RawVideoTag(40, vp6), AacFrame(21, Bytes(8, 1))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  ASSERT_EQ(harness.output.streams.size(), 1U);
  EXPECT_EQ(harness.output.streams[0].codec, penumbra::CodecId::kAac);
  EXPECT_EQ(harness.output.samples.size(), 2U);
}

TEST(FlvDemuxerTest, RejectsAFileWithOnlyUnsupportedCodecs) {
  const Bytes vp6 = {0x14, 0, 1, 2, 3};
  const Bytes file = Concat({Header(true, false), flv::RawVideoTag(0, vp6),
                             flv::RawVideoTag(40, vp6)});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  EXPECT_EQ(harness.Run(64).code(), absl::StatusCode::kUnimplemented);
  EXPECT_TRUE(harness.output.samples.empty());
}

TEST(FlvDemuxerTest, RejectsEncryptedTags) {
  const Bytes file =
      Concat({Header(true, false), AvcSequence(0, AvcConfigRecord()),
              flv::Tag(0x29, 0, Bytes(8, 0))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  EXPECT_EQ(harness.Run(64).code(), absl::StatusCode::kUnimplemented);
}

TEST(FlvDemuxerTest, RejectsInputThatIsNotFlv) {
  for (const Bytes& file : {Bytes(64, 'x'), Bytes{'F', 'L', 'V'}, Bytes{},
                            Concat({Header(true, false)})}) {
    Harness harness(file);
    harness.Start(std::nullopt, false);
    EXPECT_EQ(harness.Run(7).code(), absl::StatusCode::kDataLoss);
  }
}

TEST(FlvDemuxerTest, RejectsABrokenConfiguration) {
  const Bytes file =
      Concat({Header(true, false), AvcSequence(0, Bytes{1, 2, 3}),
              AvcFrame(0, true, 0, Nal(12))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  EXPECT_EQ(harness.Run(64).code(), absl::StatusCode::kDataLoss);
}

TEST(FlvDemuxerTest, EndsGracefullyWhenTheLastTagIsTruncated) {
  Bytes file = SimpleVideoFile(6);
  file.resize(file.size() - 9);
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(harness.output.SamplesOf(1).size(), 5U);
  const auto again = harness.Parser().Step();
  ASSERT_TRUE(again.ok());
  EXPECT_EQ(again->kind, StepKind::kEndOfStream);
}

TEST(FlvDemuxerTest, AcceptsAFinalTagWithoutItsTrailingSize) {
  Bytes file = SimpleVideoFile(4);
  file.resize(file.size() - 4);
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(harness.output.SamplesOf(1).size(), 4U);
}

TEST(FlvDemuxerTest, DoesNotWaitForADeclaredStreamThatNeverAppears) {
  const Bytes short_file = SimpleVideoFile(10, true);
  Harness at_end(short_file);
  at_end.Start(std::nullopt, false);
  ASSERT_TRUE(at_end.Run(64).ok());
  ASSERT_EQ(at_end.output.streams.size(), 1U);
  EXPECT_EQ(at_end.output.SamplesOf(1).size(), 10U);

  const Bytes long_file = SimpleVideoFile(200, true);
  Harness forced(long_file);
  forced.Start(std::nullopt, false);
  ASSERT_TRUE(forced.Run(64, 5).ok());
  ASSERT_EQ(forced.output.streams.size(), 1U);
  EXPECT_GE(forced.output.samples.size(), 5U);
}

TEST(FlvDemuxerTest, ResetStartsANewStream) {
  const Bytes file = SimpleVideoFile(5);
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  harness.Parser().Reset(0);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(harness.output.stream_announcements, 2U);
  EXPECT_EQ(harness.output.SamplesOf(1).size(), 10U);
}

TEST(FlvDemuxerTest, SkipsScriptAndUnknownTagsAndVideoCommands) {
  const Bytes file =
      Concat({Header(true, false), ScriptTag(0, Bytes{2, 0, 3, 'a', 'b', 'c'}),
              flv::Tag(30, 0, Bytes(5, 0)), AvcSequence(0, AvcConfigRecord()),
              flv::RawVideoTag(0, Bytes{0x50, 0}),
              AvcFrame(0, true, 0, Nal(12)), AvcFrame(40, false, 0, Nal(12))});
  Harness harness(file);
  harness.Start(std::nullopt, false);
  ASSERT_TRUE(harness.Run(64).ok());
  EXPECT_EQ(harness.output.SamplesOf(1).size(), 2U);
}

TEST(FlvDemuxerTest, SeeksAnAudioOnlyFileByTime) {
  Bytes file = Header(false, true);
  Bytes body = AacSequence(0, AacConfigRecord());
  for (uint32_t index = 0; index < 200; ++index) {
    const Bytes frame = AacFrame(index * 21, Bytes(8, 1));
    body.insert(body.end(), frame.begin(), frame.end());
  }
  file.insert(file.end(), body.begin(), body.end());
  Harness harness(file);
  harness.Start(file.size(), true);
  ASSERT_TRUE(harness.Run(256).ok());
  const auto point = harness.output.seek_map->SeekPointFor(
      penumbra::MediaTime::FromMicroseconds(2500000));
  ASSERT_TRUE(point.has_value());
  EXPECT_LE(point->time.InMicroseconds(), 2500000);
  EXPECT_GE(point->time.InMicroseconds(), 1500000);
  const size_t before = harness.output.samples.size();
  ASSERT_TRUE(harness.Parser().Seek(*point).ok());
  ASSERT_TRUE(harness.Run(256).ok());
  ASSERT_GT(harness.output.samples.size(), before);
  EXPECT_LE(harness.output.samples[before].dts.value * 1000,
            point->time.InMicroseconds() + 21000);
}

}
}
