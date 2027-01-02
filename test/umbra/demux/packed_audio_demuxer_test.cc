#include "umbra/demux/packed_audio_demuxer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "test_support.h"
#include "umbra/demux/demuxer.h"

namespace umbra::demux {
namespace {

std::vector<uint8_t> AdtsFrame() {
  return {0xff, 0xf1, 0x50, 0x80, 0x01, 0x1f, 0xfc, 0x00};
}

std::vector<uint8_t> Mp3Frame() {
  std::vector<uint8_t> frame(417, 0);
  frame[0] = 0xff;
  frame[1] = 0xfb;
  frame[2] = 0x90;
  frame[3] = 0x64;
  return frame;
}

std::vector<uint8_t> PackedTimestampTag(uint64_t timestamp) {
  constexpr std::string_view owner =
      "com.apple.streaming.transportStreamTimestamp";
  std::vector<uint8_t> body = {'P', 'R', 'I', 'V'};
  const size_t frame_size = owner.size() + 9;
  body.push_back(static_cast<uint8_t>((frame_size >> 21) & 0x7fU));
  body.push_back(static_cast<uint8_t>((frame_size >> 14) & 0x7fU));
  body.push_back(static_cast<uint8_t>((frame_size >> 7) & 0x7fU));
  body.push_back(static_cast<uint8_t>(frame_size & 0x7fU));
  body.insert(body.end(), {0, 0});
  body.insert(body.end(), owner.begin(), owner.end());
  body.push_back(0);
  for (int shift = 56; shift >= 0; shift -= 8) {
    body.push_back(static_cast<uint8_t>(timestamp >> shift));
  }
  std::vector<uint8_t> tag = {'I', 'D', '3', 4, 0, 0};
  tag.push_back(static_cast<uint8_t>((body.size() >> 21) & 0x7fU));
  tag.push_back(static_cast<uint8_t>((body.size() >> 14) & 0x7fU));
  tag.push_back(static_cast<uint8_t>((body.size() >> 7) & 0x7fU));
  tag.push_back(static_cast<uint8_t>(body.size() & 0x7fU));
  tag.insert(tag.end(), body.begin(), body.end());
  return tag;
}

std::vector<uint8_t> PackedTimestampTagWithExtendedHeader(uint64_t timestamp,
                                                          uint8_t version) {
  std::vector<uint8_t> tag = PackedTimestampTag(timestamp);
  const std::vector<uint8_t> extended =
      version == 4 ? std::vector<uint8_t>{0, 0, 0, 6, 1, 0}
                   : std::vector<uint8_t>{0, 0, 0, 6, 0, 0, 0, 0, 0, 0};
  tag[3] = version;
  tag[5] = static_cast<uint8_t>(tag[5] | 0x40U);
  const size_t size = tag.size() - 10 + extended.size();
  tag[6] = static_cast<uint8_t>((size >> 21) & 0x7fU);
  tag[7] = static_cast<uint8_t>((size >> 14) & 0x7fU);
  tag[8] = static_cast<uint8_t>((size >> 7) & 0x7fU);
  tag[9] = static_cast<uint8_t>(size & 0x7fU);
  tag.insert(tag.begin() + 10, extended.begin(), extended.end());
  return tag;
}

std::vector<uint8_t> Ac3Frame() {
  std::vector<uint8_t> frame = {0x0b, 0x77, 0x00, 0x00, 0x0a, 0x40, 0xe1};
  frame.resize(320, 0);
  return frame;
}

std::vector<uint8_t> Eac3Frame() {
  return {0x0b, 0x77, 0x00, 0x03, 0x00, 0x58, 0x00, 0x00};
}

std::vector<uint8_t> Eac3DependentFrame() {
  return {0x0b, 0x77, 0x40, 0x03, 0x00, 0x58, 0x00, 0x00};
}

std::vector<uint8_t> LongEac3Frame(std::vector<uint8_t> header, size_t size) {
  const size_t word = (size / 2) - 1;
  header[2] = static_cast<uint8_t>((header[2] & 0xf8U) | (word >> 8U));
  header[3] = static_cast<uint8_t>(word & 0xffU);
  header.resize(size, 0);
  return header;
}

std::vector<uint8_t> LongAdtsFrame(size_t size) {
  std::vector<uint8_t> frame = AdtsFrame();
  frame[4] = static_cast<uint8_t>(size >> 3U);
  frame[5] = static_cast<uint8_t>(((size & 0x07U) << 5U) | 0x1fU);
  frame.resize(size, 0);
  return frame;
}

std::vector<uint8_t> XingFrame() {
  std::vector<uint8_t> frame = Mp3Frame();
  frame[36] = 'X';
  frame[37] = 'i';
  frame[38] = 'n';
  frame[39] = 'g';
  frame[43] = 1;
  frame[47] = 3;
  frame[48] = 'L';
  frame[49] = 'A';
  frame[50] = 'M';
  frame[51] = 'E';
  frame[69] = 0x24;
  frame[70] = 0;
  frame[71] = 100;
  return frame;
}

std::vector<uint8_t> VbriFrame() {
  std::vector<uint8_t> frame = Mp3Frame();
  frame[36] = 'V';
  frame[37] = 'B';
  frame[38] = 'R';
  frame[39] = 'I';
  frame[53] = 3;
  return frame;
}

void Append(std::vector<uint8_t>& destination,
            const std::vector<uint8_t>& source) {
  destination.insert(destination.end(), source.begin(), source.end());
}

std::vector<uint8_t> ReadFixture(const std::string& name) {
  std::ifstream stream(std::string(LUX_DEMUX_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

std::vector<uint8_t> Mp3Frames(size_t count) {
  std::vector<uint8_t> bytes;
  for (size_t index = 0; index < count; ++index) {
    Append(bytes, Mp3Frame());
  }
  return bytes;
}

std::vector<uint8_t> Mp3FrameAtDoubleTheBitrate() {
  std::vector<uint8_t> frame = Mp3Frame();
  frame[2] = 0xd0;
  frame.resize(835, 0);
  return frame;
}

penumbra::TimeDelta Mp3Duration(int64_t frames) {
  return penumbra::TimeDelta::FromMicroseconds(
      ((frames * 1152 * 1000000) + 22050) / 44100);
}

void Feed(Demuxer& demuxer, const std::vector<uint8_t>& file, size_t until) {
  const auto offset = static_cast<size_t>(demuxer.NextOffset());
  ASSERT_LE(offset, until);
  ASSERT_TRUE(
      demuxer
          .Append(offset, penumbra::SharedBytes::Copy(
                              std::span(file).subspan(offset, until - offset)))
          .ok());
  while (true) {
    const absl::StatusOr<StepResult> step = demuxer.Step();
    ASSERT_TRUE(step.ok()) << step.status();
    if (step->kind != StepKind::kYield) {
      return;
    }
  }
}

size_t DriveAsAsked(Demuxer& demuxer, const std::vector<uint8_t>& file) {
  size_t requests = 0;
  while (true) {
    const absl::StatusOr<StepResult> step = demuxer.Step();
    if (!step.ok()) {
      ADD_FAILURE() << step.status();
      return requests;
    }
    if (step->kind == StepKind::kEndOfStream) {
      return requests;
    }
    if (step->kind != StepKind::kNeedMoreData) {
      continue;
    }
    const auto offset = static_cast<size_t>(step->byte_offset);
    if (offset >= file.size()) {
      demuxer.EndOfInput();
      continue;
    }
    ++requests;
    const size_t count =
        std::min(static_cast<size_t>(step->wanted_bytes), file.size() - offset);
    const absl::Status appended = demuxer.Append(
        offset,
        penumbra::SharedBytes::Copy(std::span(file).subspan(offset, count)));
    if (!appended.ok()) {
      ADD_FAILURE() << appended;
      return requests;
    }
  }
}

using MakeDemuxer = std::unique_ptr<Demuxer> (*)(DemuxerOutput&);

template <typename Kind>
std::unique_ptr<Demuxer> MakeAs(DemuxerOutput& output) {
  return std::make_unique<Kind>(output);
}

std::string Render(const test::RecordingOutput& output) {
  std::string text;
  for (size_t index = 0; index < output.streams.size(); ++index) {
    const penumbra::StreamInfo& stream = output.streams[index];
    text += "stream " + std::to_string(index) + " " +
            std::string(penumbra::CodecName(stream.codec)) + " " +
            stream.time_base.ToString() + "\n";
    for (const penumbra::EncodedSample& sample : output.samples) {
      text += std::to_string(sample.pts.value) + " " +
              std::to_string(sample.dts.value) + " " +
              std::to_string(sample.duration.value) + " " +
              std::to_string(sample.data.size()) + " " +
              (sample.key_frame ? "K\n" : "_\n");
    }
  }
  return text;
}

std::string ReadGolden(const std::string& name) {
  const std::vector<uint8_t> bytes = ReadFixture(name + ".packets");
  return {bytes.begin(), bytes.end()};
}

TEST(PackedAudioDemuxerTest, ParsesAdtsAndBuildsAudioSpecificConfig) {
  std::vector<uint8_t> bytes;
  Append(bytes, AdtsFrame());
  Append(bytes, AdtsFrame());
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 1);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.streams.size(), 1U);
  EXPECT_EQ(output.streams.front().codec, penumbra::CodecId::kAac);
  EXPECT_EQ(output.streams.front().aac_framing, penumbra::AacFraming::kAdts);
  ASSERT_EQ(output.streams.front().codec_config.size(), 2U);
  EXPECT_TRUE(std::ranges::equal(output.streams.front().codec_config.span(),
                                 std::array<uint8_t, 2>{0x12, 0x10}));
  ASSERT_EQ(output.samples.size(), 2U);
  EXPECT_EQ(output.samples[0].pts.value, 0);
  EXPECT_EQ(output.samples[0].duration.value, 1024);
  EXPECT_EQ(output.samples[1].pts.value, 1024);
  ASSERT_NE(output.seek_map, nullptr);
  EXPECT_EQ(output.seek_map->Duration(),
            penumbra::TimeDelta::FromMicroseconds(46440));
  const auto seek = output.seek_map->SeekPointFor(
      penumbra::MediaTime::FromMicroseconds(30000));
  ASSERT_TRUE(seek.has_value());
  EXPECT_EQ(seek->byte_offset, 8U);
}

TEST(PackedAudioDemuxerTest, EmitsId3WithoutChangingAudioTimestamps) {
  std::vector<uint8_t> bytes = {'I', 'D', '3', 4, 0, 0, 0, 0, 0, 0};
  Append(bytes, AdtsFrame());
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 3);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.items.size(), 1U);
  EXPECT_EQ(output.items.front().payload.size(), 10U);
  ASSERT_EQ(output.samples.size(), 1U);
  EXPECT_EQ(output.samples.front().pts.value, 0);
  EXPECT_EQ(output.samples.front().duration.value, 1024);
}

TEST(PackedAudioDemuxerTest, UsesId3PrivateTimestampForFirstFrame) {
  std::vector<uint8_t> bytes = PackedTimestampTag(900000);
  Append(bytes, AdtsFrame());
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 5);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.samples.size(), 1U);
  EXPECT_EQ(output.samples.front().pts.value, 441000);
  EXPECT_EQ(output.samples.front().duration.value, 1024);
}

TEST(PackedAudioDemuxerTest, SeekingToFirstFrameRetainsItsOriginalTimestamp) {
  auto bytes = PackedTimestampTag(900000);
  const auto frame = AdtsFrame();
  Append(bytes, frame);
  Append(bytes, PackedTimestampTag(1800000));
  Append(bytes, frame);
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  const auto result = test::DriveBytes(demuxer, bytes, bytes.size());
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.samples.size(), 2U);
  const auto first_pts = output.samples.front().pts;
  EXPECT_EQ(first_pts.value, 441000);
  ASSERT_NE(output.seek_map, nullptr);
  const auto point =
      output.seek_map->SeekPointFor(penumbra::MediaTime::FromSeconds(10));
  ASSERT_TRUE(point.has_value());
  const auto offset = demuxer.Seek(*point);
  ASSERT_TRUE(offset.ok()) << offset.status();
  ASSERT_TRUE(demuxer.Append(*offset, penumbra::SharedBytes::Copy(frame)).ok());
  const auto step = demuxer.Step();
  ASSERT_TRUE(step.ok()) << step.status();
  ASSERT_EQ(output.samples.size(), 3U);
  EXPECT_EQ(output.samples.back().pts, first_pts);
  EXPECT_TRUE(output.samples.back().discontinuity);
}

TEST(PackedAudioDemuxerTest, UnwrapsId3PrivateTimestampAcrossSegments) {
  const uint64_t wrap = uint64_t{1} << 33;
  std::vector<uint8_t> first = PackedTimestampTag(wrap - 45000);
  Append(first, AdtsFrame());
  std::vector<uint8_t> second = PackedTimestampTag(45000);
  Append(second, AdtsFrame());
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  ASSERT_TRUE(test::DriveBytes(demuxer, first, first.size()).status.ok());
  demuxer.Reset(0);
  ASSERT_TRUE(test::DriveBytes(demuxer, second, second.size()).status.ok());
  ASSERT_EQ(output.samples.size(), 2U);
  EXPECT_EQ(output.samples[1].pts.value - output.samples[0].pts.value, 44100);
}

TEST(PackedAudioDemuxerTest, ParsesDolbyPackedAudioFrames) {
  std::vector<uint8_t> ac3_bytes;
  Append(ac3_bytes, Ac3Frame());
  Append(ac3_bytes, Ac3Frame());
  test::RecordingOutput ac3_output;
  Ac3Demuxer ac3_demuxer(ac3_output);
  const test::DriveResult ac3_result =
      test::DriveBytes(ac3_demuxer, ac3_bytes, 37);
  ASSERT_TRUE(ac3_result.status.ok()) << ac3_result.status;
  ASSERT_EQ(ac3_output.samples.size(), 2U);
  EXPECT_EQ(ac3_output.streams.front().codec, penumbra::CodecId::kAc3);
  EXPECT_EQ(ac3_output.samples[1].pts.value, 1536);

  std::vector<uint8_t> eac3_bytes;
  Append(eac3_bytes, Eac3Frame());
  Append(eac3_bytes, Eac3Frame());
  test::RecordingOutput eac3_output;
  Eac3Demuxer eac3_demuxer(eac3_output);
  const test::DriveResult eac3_result =
      test::DriveBytes(eac3_demuxer, eac3_bytes, 3);
  ASSERT_TRUE(eac3_result.status.ok()) << eac3_result.status;
  ASSERT_EQ(eac3_output.samples.size(), 2U);
  EXPECT_EQ(eac3_output.streams.front().codec, penumbra::CodecId::kEac3);
  EXPECT_EQ(eac3_output.samples[1].pts.value, 256);
}

TEST(PackedAudioDemuxerTest,
     SkipsTheId3ExtendedHeaderBeforeFindingTheTimestamp) {
  for (const uint8_t version : {uint8_t{3}, uint8_t{4}}) {
    SCOPED_TRACE(static_cast<int>(version));
    std::vector<uint8_t> bytes =
        PackedTimestampTagWithExtendedHeader(900000, version);
    Append(bytes, AdtsFrame());
    test::RecordingOutput output;
    AdtsDemuxer demuxer(output);
    const test::DriveResult result = test::DriveBytes(demuxer, bytes, 5);
    ASSERT_TRUE(result.status.ok()) << result.status;
    ASSERT_EQ(output.samples.size(), 1U);
    EXPECT_EQ(output.samples.front().pts.value, 441000);
  }
}

TEST(PackedAudioDemuxerTest, IgnoresAnId3ExtendedHeaderLargerThanTheTag) {
  std::vector<uint8_t> bytes = PackedTimestampTagWithExtendedHeader(900000, 4);
  bytes[13] = 0x7f;
  Append(bytes, AdtsFrame());
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 5);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.samples.size(), 1U);
  EXPECT_EQ(output.samples.front().pts.value, 0);
}

TEST(PackedAudioDemuxerTest,
     GroupsEac3DependentFramesWithTheirIndependentFrame) {
  std::vector<uint8_t> bytes;
  Append(bytes, Eac3Frame());
  Append(bytes, Eac3DependentFrame());
  Append(bytes, Eac3Frame());
  Append(bytes, Eac3DependentFrame());
  Append(bytes, Eac3DependentFrame());
  for (const size_t chunk : {size_t{3}, size_t{8}, bytes.size()}) {
    SCOPED_TRACE(chunk);
    test::RecordingOutput output;
    Eac3Demuxer demuxer(output);
    const test::DriveResult result = test::DriveBytes(demuxer, bytes, chunk);
    ASSERT_TRUE(result.status.ok()) << result.status;
    ASSERT_EQ(output.streams.size(), 1U);
    ASSERT_EQ(output.samples.size(), 2U);
    EXPECT_EQ(output.samples[0].data.size(), 16U);
    EXPECT_EQ(output.samples[1].data.size(), 24U);
    EXPECT_EQ(output.samples[0].pts.value, 0);
    EXPECT_EQ(output.samples[1].pts.value, 256);
    EXPECT_EQ(output.samples[1].duration.value, 256);
  }
}

TEST(PackedAudioDemuxerTest, Eac3DependentFramesChangeTheDecoderConfiguration) {
  const std::vector<uint8_t> plain = Eac3Frame();
  std::vector<uint8_t> grouped = Eac3Frame();
  Append(grouped, Eac3DependentFrame());
  test::RecordingOutput plain_output;
  Eac3Demuxer plain_demuxer(plain_output);
  ASSERT_TRUE(test::DriveBytes(plain_demuxer, plain, plain.size()).status.ok());
  test::RecordingOutput grouped_output;
  Eac3Demuxer grouped_demuxer(grouped_output);
  ASSERT_TRUE(
      test::DriveBytes(grouped_demuxer, grouped, grouped.size()).status.ok());
  ASSERT_EQ(plain_output.streams.size(), 1U);
  ASSERT_EQ(grouped_output.streams.size(), 1U);
  EXPECT_NE(plain_output.streams.front().codec_config.size(),
            grouped_output.streams.front().codec_config.size());
}

TEST(PackedAudioDemuxerTest, GroupsEac3DependentFramesLongerThanTheirHeader) {
  const std::vector<uint8_t> independent = LongEac3Frame(Eac3Frame(), 384);
  const std::vector<uint8_t> dependent =
      LongEac3Frame(Eac3DependentFrame(), 256);
  std::vector<uint8_t> bytes;
  for (int unit = 0; unit < 3; ++unit) {
    Append(bytes, independent);
    Append(bytes, dependent);
  }
  test::RecordingOutput output;
  Eac3Demuxer demuxer(output);
  Feed(demuxer, bytes, independent.size() + (2 * dependent.size()));
  ASSERT_EQ(output.samples.size(), 1U);
  EXPECT_EQ(output.samples.front().data.size(), 640U);

  test::RecordingOutput whole_output;
  Eac3Demuxer whole(whole_output);
  ASSERT_TRUE(test::DriveBytes(whole, bytes, bytes.size()).status.ok());
  ASSERT_EQ(whole_output.samples.size(), 3U);
  for (const penumbra::EncodedSample& sample : whole_output.samples) {
    EXPECT_EQ(sample.data.size(), 640U);
  }
}

TEST(PackedAudioDemuxerTest, AsksForTheBytesItLacksRatherThanOneAtATime) {
  constexpr size_t kFrames = 12;
  constexpr size_t kRequestsPerFrame = 5;
  struct Case {
    MakeDemuxer make;
    std::vector<uint8_t> unit;
  };
  std::vector<uint8_t> grouped = LongEac3Frame(Eac3Frame(), 384);
  Append(grouped, LongEac3Frame(Eac3DependentFrame(), 256));
  const std::array<Case, 5> cases = {
      {{.make = MakeAs<AdtsDemuxer>, .unit = LongAdtsFrame(200)},
       {.make = MakeAs<Ac3Demuxer>, .unit = Ac3Frame()},
       {.make = MakeAs<Eac3Demuxer>, .unit = LongEac3Frame(Eac3Frame(), 384)},
       {.make = MakeAs<Eac3Demuxer>, .unit = grouped},
       {.make = MakeAs<Mp3Demuxer>, .unit = Mp3Frame()}}};
  for (size_t index = 0; index < cases.size(); ++index) {
    SCOPED_TRACE(index);
    std::vector<uint8_t> file;
    for (size_t frame = 0; frame < kFrames; ++frame) {
      Append(file, cases.at(index).unit);
    }
    test::RecordingOutput output;
    const std::unique_ptr<Demuxer> demuxer = cases.at(index).make(output);
    const size_t requests = DriveAsAsked(*demuxer, file);
    ASSERT_EQ(output.samples.size(), kFrames);
    for (const penumbra::EncodedSample& sample : output.samples) {
      EXPECT_EQ(sample.data.size(), cases.at(index).unit.size());
    }
    EXPECT_LE(requests, kFrames * kRequestsPerFrame);
  }
}

TEST(PackedAudioDemuxerTest, DropsALeadingEac3DependentFrame) {
  std::vector<uint8_t> bytes = Eac3DependentFrame();
  Append(bytes, Eac3Frame());
  test::RecordingOutput output;
  Eac3Demuxer demuxer(output);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 5);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.samples.size(), 1U);
  EXPECT_EQ(output.samples.front().data.size(), 8U);
  EXPECT_EQ(output.samples.front().pts.value, 0);
}

TEST(PackedAudioDemuxerTest, ParsesMp3FramesAndSupportsFrameSeek) {
  std::vector<uint8_t> bytes;
  Append(bytes, Mp3Frame());
  Append(bytes, Mp3Frame());
  Append(bytes, Mp3Frame());
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 23);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.samples.size(), 3U);
  EXPECT_EQ(output.streams.front().codec, penumbra::CodecId::kMp3);
  EXPECT_EQ(output.samples[2].pts.value, 2304);
  ASSERT_NE(output.seek_map, nullptr);
  const auto point =
      output.seek_map->SeekPointFor(penumbra::MediaTime::FromMilliseconds(30));
  ASSERT_TRUE(point.has_value());
  EXPECT_EQ(point->byte_offset, 417U);
  const size_t seek_map_count = output.seek_map_count;
  const auto frame = penumbra::SharedBytes::Copy(Mp3Frame());
  const auto expected_pts = output.samples[1].pts;
  for (size_t index = 0; index < 2; ++index) {
    const auto offset = demuxer.Seek(*point);
    ASSERT_TRUE(offset.ok()) << offset.status();
    EXPECT_EQ(*offset, 417U);
    ASSERT_TRUE(demuxer.Append(*offset, frame).ok());
    const auto step = demuxer.Step();
    ASSERT_TRUE(step.ok()) << step.status();
    ASSERT_EQ(output.samples.size(), 4 + index);
    EXPECT_EQ(output.samples.back().pts, expected_pts);
    EXPECT_TRUE(output.samples.back().discontinuity);
    EXPECT_EQ(output.seek_map_count, seek_map_count);
  }
}

TEST(PackedAudioDemuxerTest, EstimatesDurationFromTheSourceSize) {
  const std::vector<uint8_t> bytes = Mp3Frames(100);
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  Feed(demuxer, bytes, size_t{31} * 417);
  ASSERT_EQ(output.samples.size(), 31U);
  EXPECT_EQ(output.seek_map, nullptr);
  Feed(demuxer, bytes, size_t{32} * 417);
  ASSERT_NE(output.seek_map, nullptr);
  EXPECT_EQ(output.seek_map->Duration(), Mp3Duration(100));
  EXPECT_TRUE(output.seek_map->RefinesDuration());
}

TEST(PackedAudioDemuxerTest, PublishesTheExactDurationOfAShortFileAtItsEnd) {
  const std::vector<uint8_t> bytes = Mp3Frames(3);
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size() + 4096, true);
  ASSERT_TRUE(test::DriveBytes(demuxer, bytes, 64).status.ok());
  ASSERT_NE(output.seek_map, nullptr);
  EXPECT_EQ(output.seek_map_count, 1U);
  EXPECT_EQ(output.seek_map->Duration(), Mp3Duration(3));
}

TEST(PackedAudioDemuxerTest, RefinesTheEstimateWhenTheBitrateChanges) {
  std::vector<uint8_t> bytes = Mp3Frames(32);
  for (size_t index = 0; index < 96; ++index) {
    Append(bytes, Mp3FrameAtDoubleTheBitrate());
  }
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  Feed(demuxer, bytes, size_t{32} * 417);
  ASSERT_NE(output.seek_map, nullptr);
  const penumbra::TimeDelta first = output.seek_map->Duration();
  EXPECT_GT(first, Mp3Duration(200));
  Feed(demuxer, bytes, bytes.size());
  EXPECT_LT(output.seek_map->Duration(), first);
  demuxer.EndOfInput();
  const absl::StatusOr<StepResult> end = demuxer.Step();
  ASSERT_TRUE(end.ok()) << end.status();
  EXPECT_EQ(end->kind, StepKind::kEndOfStream);
  EXPECT_EQ(output.seek_map->Duration(), Mp3Duration(128));
}

TEST(PackedAudioDemuxerTest, LeavesDurationUnknownWithoutASourceSize) {
  const std::vector<uint8_t> bytes = Mp3Frames(40);
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  Feed(demuxer, bytes, 417);
  ASSERT_NE(output.seek_map, nullptr);
  EXPECT_FALSE(output.seek_map->Duration().is_finite());
  Feed(demuxer, bytes, bytes.size());
  EXPECT_EQ(output.seek_map_count, 1U);
  demuxer.EndOfInput();
  ASSERT_TRUE(demuxer.Step().ok());
  EXPECT_EQ(output.seek_map->Duration(), Mp3Duration(40));
}

TEST(PackedAudioDemuxerTest, RefusesSeekPointsMissingFromTheFrameIndex) {
  const std::vector<uint8_t> bytes = Mp3Frames(3);
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  ASSERT_TRUE(test::DriveBytes(demuxer, bytes, bytes.size()).status.ok());
  ASSERT_NE(output.seek_map, nullptr);
  const auto point =
      output.seek_map->SeekPointFor(penumbra::MediaTime::FromMilliseconds(30));
  ASSERT_TRUE(point.has_value());
  SeekPoint between_frames = *point;
  ++between_frames.byte_offset;
  SeekPoint wrong_time = *point;
  wrong_time.time = penumbra::MediaTime::Zero();
  SeekPoint past_the_end = *point;
  past_the_end.byte_offset = bytes.size();
  for (const SeekPoint& stale : {between_frames, wrong_time, past_the_end}) {
    const auto refused = demuxer.Seek(stale);
    EXPECT_EQ(refused.status().code(), absl::StatusCode::kInvalidArgument);
  }
  const auto offset = demuxer.Seek(*point);
  ASSERT_TRUE(offset.ok()) << offset.status();
  EXPECT_EQ(*offset, point->byte_offset);
}

TEST(PackedAudioDemuxerTest, AnEarlierSeekMapReachesFramesReadLater) {
  const std::vector<uint8_t> bytes = Mp3Frames(48);
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  Feed(demuxer, bytes, size_t{32} * 417);
  ASSERT_NE(output.seek_map, nullptr);
  const std::shared_ptr<const SeekMap> early = output.seek_map;
  Feed(demuxer, bytes, bytes.size());
  const auto point =
      early->SeekPointFor(penumbra::MediaTime::FromMilliseconds(1100));
  ASSERT_TRUE(point.has_value());
  EXPECT_EQ(point->byte_offset, 42U * 417U);
}

TEST(PackedAudioDemuxerTest, UsesXingDurationAndLameTrims) {
  std::vector<uint8_t> bytes;
  Append(bytes, XingFrame());
  Append(bytes, Mp3Frame());
  Append(bytes, Mp3Frame());
  Append(bytes, Mp3Frame());
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 127);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.samples.size(), 3U);
  EXPECT_EQ(output.samples.front().trim_start.value, 576);
  EXPECT_EQ(output.samples.back().trim_end.value, 100);
  EXPECT_EQ(output.seek_map->Duration(),
            penumbra::TimeDelta::FromMicroseconds(63039));
}

TEST(PackedAudioDemuxerTest, DetectsAnId3v1Trailer) {
  std::vector<uint8_t> bytes;
  Append(bytes, AdtsFrame());
  std::vector<uint8_t> trailer(128, 0);
  trailer[0] = 'T';
  trailer[1] = 'A';
  trailer[2] = 'G';
  Append(bytes, trailer);
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 19);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.items.size(), 1U);
  EXPECT_EQ(output.items.front().payload.size(), 128U);
}

TEST(PackedAudioDemuxerTest, DetectsAnId3v1TrailerWithoutKnownSourceSize) {
  std::vector<uint8_t> bytes;
  Append(bytes, AdtsFrame());
  std::vector<uint8_t> trailer(128, 0);
  trailer[0] = 'T';
  trailer[1] = 'A';
  trailer[2] = 'G';
  Append(bytes, trailer);
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 19);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.items.size(), 1U);
  EXPECT_EQ(output.items.front().payload.size(), 128U);
}

TEST(PackedAudioDemuxerTest, UsesVbriFrameCountForDurationAndSeeking) {
  std::vector<uint8_t> bytes;
  Append(bytes, VbriFrame());
  Append(bytes, Mp3Frame());
  Append(bytes, Mp3Frame());
  test::RecordingOutput output;
  Mp3Demuxer demuxer(output);
  demuxer.SetSourceInfo(bytes.size(), true);
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 97);
  ASSERT_TRUE(result.status.ok()) << result.status;
  ASSERT_EQ(output.samples.size(), 2U);
  EXPECT_EQ(output.seek_map->Duration(),
            penumbra::TimeDelta::FromMicroseconds(78367));
  const auto point = output.seek_map->SeekPointFor(
      penumbra::MediaTime::FromMicroseconds(40000));
  ASSERT_TRUE(point.has_value());
  EXPECT_EQ(point->byte_offset, 834U);
  EXPECT_LT(40000 - point->time.InMicroseconds(), 26200);
}

TEST(PackedAudioGoldenTest, AdtsPacketsMatchTheGoldenTable) {
  const std::vector<uint8_t> bytes = ReadFixture("packed_aac.aac");
  ASSERT_FALSE(bytes.empty());
  const std::string golden = ReadGolden("packed_aac.aac");
  for (const size_t chunk : {size_t{1}, size_t{1500}}) {
    test::RecordingOutput output;
    AdtsDemuxer demuxer(output);
    demuxer.SetSourceInfo(bytes.size(), true);
    ASSERT_TRUE(test::DriveBytes(demuxer, bytes, chunk).status.ok());
    EXPECT_EQ(Render(output), golden);
    EXPECT_EQ(output.seek_map->Duration(),
              penumbra::TimeDelta::FromMicroseconds(325079));
    const auto point = output.seek_map->SeekPointFor(
        penumbra::MediaTime::FromMicroseconds(150000));
    ASSERT_TRUE(point.has_value());
    EXPECT_LT(150000 - point->time.InMicroseconds(), 24000);
  }
}

TEST(PackedAudioGoldenTest, Mp3PacketsMatchTheGoldenTableAndGaplessDuration) {
  const std::vector<uint8_t> bytes = ReadFixture("packed_mp3.mp3");
  ASSERT_FALSE(bytes.empty());
  const std::string golden = ReadGolden("packed_mp3.mp3");
  for (const size_t chunk : {size_t{1}, size_t{1500}}) {
    test::RecordingOutput output;
    Mp3Demuxer demuxer(output);
    demuxer.SetSourceInfo(bytes.size(), true);
    ASSERT_TRUE(test::DriveBytes(demuxer, bytes, chunk).status.ok());
    EXPECT_EQ(Render(output), golden);
    EXPECT_EQ(output.seek_map->Duration(),
              penumbra::TimeDelta::FromMicroseconds(300000));
    const auto point = output.seek_map->SeekPointFor(
        penumbra::MediaTime::FromMicroseconds(150000));
    ASSERT_TRUE(point.has_value());
    EXPECT_LT(150000 - point->time.InMicroseconds(), 27000);
  }
}

std::vector<uint8_t> Ac3Ciphertext() {
  std::vector<uint8_t> frame = Ac3Frame();
  std::fill(frame.begin() + 16, frame.end(), 0x5a);
  return frame;
}

FrameDecryptor ClearingDecryptor(std::vector<size_t>& calls) {
  return [&calls](std::span<const uint8_t> frame)
             -> absl::StatusOr<std::vector<uint8_t>> {
    calls.push_back(frame.size());
    std::vector<uint8_t> clear(frame.begin(), frame.end());
    if (clear.size() > 16) {
      std::fill(clear.begin() + 16, clear.end(), 0);
    }
    return clear;
  };
}

TEST(PackedAudioDemuxerTest, DecryptsEachFrameWithTheFrameDecryptor) {
  std::vector<uint8_t> bytes;
  Append(bytes, Ac3Ciphertext());
  Append(bytes, Ac3Ciphertext());
  test::RecordingOutput output;
  Ac3Demuxer demuxer(output);
  std::vector<size_t> calls;
  demuxer.SetFrameDecryptor(ClearingDecryptor(calls));
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 37);
  ASSERT_TRUE(result.status.ok()) << result.status;
  EXPECT_EQ(calls, (std::vector<size_t>{320, 320}));
  ASSERT_EQ(output.samples.size(), 2U);
  for (const penumbra::EncodedSample& sample : output.samples) {
    EXPECT_TRUE(std::ranges::equal(sample.data.span(), Ac3Frame()));
  }
}

TEST(PackedAudioDemuxerTest, DecryptsAWholeEac3AccessUnitAtOnce) {
  std::vector<uint8_t> bytes;
  Append(bytes, Eac3Frame());
  Append(bytes, Eac3DependentFrame());
  Append(bytes, Eac3Frame());
  test::RecordingOutput output;
  Eac3Demuxer demuxer(output);
  std::vector<size_t> calls;
  demuxer.SetFrameDecryptor(ClearingDecryptor(calls));
  const test::DriveResult result = test::DriveBytes(demuxer, bytes, 3);
  ASSERT_TRUE(result.status.ok()) << result.status;
  EXPECT_EQ(calls, (std::vector<size_t>{16, 8}));
  EXPECT_EQ(output.samples.size(), 2U);
}

TEST(PackedAudioDemuxerTest, FrameDecryptorErrorsStopTheDemuxer) {
  std::vector<uint8_t> bytes;
  Append(bytes, AdtsFrame());
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  demuxer.SetFrameDecryptor(
      [](std::span<const uint8_t>) -> absl::StatusOr<std::vector<uint8_t>> {
        return absl::DataLossError("bad key");
      });
  const test::DriveResult result =
      test::DriveBytes(demuxer, bytes, bytes.size());
  EXPECT_EQ(result.status.code(), absl::StatusCode::kDataLoss);
  EXPECT_TRUE(output.samples.empty());
}

TEST(PackedAudioDemuxerTest, FrameDecryptorMustKeepTheFrameSize) {
  std::vector<uint8_t> bytes;
  Append(bytes, AdtsFrame());
  test::RecordingOutput output;
  AdtsDemuxer demuxer(output);
  demuxer.SetFrameDecryptor([](std::span<const uint8_t> frame)
                                -> absl::StatusOr<std::vector<uint8_t>> {
    return std::vector<uint8_t>(frame.begin(), frame.end() - 1);
  });
  const test::DriveResult result =
      test::DriveBytes(demuxer, bytes, bytes.size());
  EXPECT_FALSE(result.status.ok());
  EXPECT_TRUE(output.samples.empty());
}

TEST(PackedAudioDemuxerTest, ReportsItsKind) {
  test::RecordingOutput output;
  EXPECT_EQ(AdtsDemuxer(output).kind(), PackedAudioKind::kAdts);
  EXPECT_EQ(Mp3Demuxer(output).kind(), PackedAudioKind::kMp3);
  EXPECT_EQ(Ac3Demuxer(output).kind(), PackedAudioKind::kAc3);
  EXPECT_EQ(Eac3Demuxer(output).kind(), PackedAudioKind::kEac3);
}

}
}
