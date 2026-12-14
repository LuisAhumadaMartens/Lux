#include <AudioToolbox/AudioToolbox.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/apple/core_media_convert.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "test_support.h"
#include "umbra/demux/mp4_demuxer.h"

namespace penumbra::apple {
namespace {

struct AudioClip {
  StreamInfo info;
  std::vector<EncodedSample> samples;
};

AudioClip LoadAacClip() {
  std::ifstream file(std::string(LUX_DECODE_FIXTURE_DIR) + "/aac_lc.m4a", std::ios::binary);
  EXPECT_TRUE(file.is_open());
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  umbra::demux::test::RecordingOutput output;
  umbra::demux::Mp4Demuxer demuxer(output);
  const auto result = umbra::demux::test::DriveBytes(demuxer, bytes, 4096);
  EXPECT_TRUE(result.status.ok()) << result.status;
  AudioClip clip;
  for (const StreamInfo& stream : output.streams) {
    if (std::holds_alternative<AudioInfo>(stream.format)) {
      clip.info = stream;
      clip.samples = output.SamplesOf(stream.track_id);
      break;
    }
  }
  EXPECT_FALSE(clip.samples.empty());
  return clip;
}

StreamInfo SyntheticInfo(CodecId codec, int32_t sample_rate, int32_t channels) {
  StreamInfo info;
  info.track_id = 1;
  info.codec = codec;
  info.format = AudioInfo{.sample_rate = sample_rate,
                          .channel_count = channels,
                          .channel_mask = 0,
                          .sample_format = SampleFormat::kUnknown};
  return info;
}

AudioStreamBasicDescription DescriptionOf(CMAudioFormatDescriptionRef format) {
  const AudioStreamBasicDescription* description =
      CMAudioFormatDescriptionGetStreamBasicDescription(format);
  EXPECT_NE(description, nullptr);
  return description != nullptr ? *description : AudioStreamBasicDescription{};
}

struct PacketFeed {
  std::vector<uint8_t> data;
  UInt32 size;
  bool consumed;
  AudioStreamPacketDescription description;
};

OSStatus ProvidePacket([[maybe_unused]] AudioConverterRef converter, UInt32* packets,
                       AudioBufferList* list, AudioStreamPacketDescription** descriptions,
                       void* user_data) {
  auto* feed = static_cast<PacketFeed*>(user_data);
  if (feed->consumed) {
    *packets = 0;
    return noErr;
  }
  feed->consumed = true;
  feed->description = {
      .mStartOffset = 0, .mVariableFramesInPacket = 0, .mDataByteSize = feed->size};
  list->mNumberBuffers = 1;
  list->mBuffers[0].mData = feed->data.data();
  list->mBuffers[0].mDataByteSize = feed->size;
  list->mBuffers[0].mNumberChannels = 0;
  *descriptions = &feed->description;
  *packets = 1;
  return noErr;
}

TEST(CoreMediaAudioTest, AacFormatDescriptionCarriesTheStreamParameters) {
  const AudioClip clip = LoadAacClip();
  const auto& audio = std::get<AudioInfo>(clip.info.format);
  const auto format = CreateAudioFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const AudioStreamBasicDescription description = DescriptionOf(format->get());
  EXPECT_EQ(description.mFormatID, kAudioFormatMPEG4AAC);
  EXPECT_EQ(description.mSampleRate, static_cast<double>(audio.sample_rate));
  EXPECT_EQ(description.mChannelsPerFrame, static_cast<UInt32>(audio.channel_count));
  EXPECT_EQ(description.mFramesPerPacket, 1024U);
  size_t cookie_size = 0;
  EXPECT_NE(CMAudioFormatDescriptionGetMagicCookie(format->get(), &cookie_size), nullptr);
  EXPECT_GT(cookie_size, clip.info.codec_config.size());
}

TEST(CoreMediaAudioTest, AacSamplesDecodeThroughTheFormatDescription) {
  const AudioClip clip = LoadAacClip();
  const auto format = CreateAudioFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const AudioStreamBasicDescription input = DescriptionOf(format->get());
  const AudioStreamBasicDescription output = {
      .mSampleRate = input.mSampleRate,
      .mFormatID = kAudioFormatLinearPCM,
      .mFormatFlags = kAudioFormatFlagsNativeFloatPacked,
      .mBytesPerPacket = 4 * input.mChannelsPerFrame,
      .mFramesPerPacket = 1,
      .mBytesPerFrame = 4 * input.mChannelsPerFrame,
      .mChannelsPerFrame = input.mChannelsPerFrame,
      .mBitsPerChannel = 32,
      .mReserved = 0,
  };
  AudioConverterRef converter = nullptr;
  ASSERT_EQ(AudioConverterNew(&input, &output, &converter), noErr);
  size_t cookie_size = 0;
  const void* cookie = CMAudioFormatDescriptionGetMagicCookie(format->get(), &cookie_size);
  ASSERT_NE(cookie, nullptr);
  ASSERT_EQ(AudioConverterSetProperty(converter, kAudioConverterDecompressionMagicCookie,
                                      static_cast<UInt32>(cookie_size), cookie),
            noErr);
  const EncodedSample& sample = clip.samples[1];
  PacketFeed feed = {
      .data = std::vector<uint8_t>(sample.data.span().begin(), sample.data.span().end()),
      .size = static_cast<UInt32>(sample.data.size()),
      .consumed = false,
      .description = {}};
  std::vector<float> pcm(size_t{1024} * input.mChannelsPerFrame);
  AudioBufferList list = {};
  list.mNumberBuffers = 1;
  list.mBuffers[0].mNumberChannels = input.mChannelsPerFrame;
  list.mBuffers[0].mDataByteSize = static_cast<UInt32>(pcm.size() * sizeof(float));
  list.mBuffers[0].mData = pcm.data();
  UInt32 frames = 1024;
  EXPECT_EQ(
      AudioConverterFillComplexBuffer(converter, ProvidePacket, &feed, &frames, &list, nullptr),
      noErr);
  EXPECT_EQ(frames, 1024U);
  AudioConverterDispose(converter);
}

TEST(CoreMediaAudioTest, AacSampleBufferKeepsTimingAndPayload) {
  const AudioClip clip = LoadAacClip();
  const auto format = CreateAudioFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const EncodedSample& sample = clip.samples[2];
  const auto buffer = CreateAudioSampleBuffer(sample, clip.info, format->get());
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  EXPECT_TRUE(CMSampleBufferIsValid(buffer->get()));
  EXPECT_EQ(CMSampleBufferGetNumSamples(buffer->get()), 1);
  EXPECT_EQ(CMSampleBufferGetFormatDescription(buffer->get()),
            static_cast<CMFormatDescriptionRef>(format->get()));
  EXPECT_EQ(CMTimeCompare(CMSampleBufferGetPresentationTimeStamp(buffer->get()),
                          ToCoreMediaTime(sample.pts)),
            0);
  CMBlockBufferRef payload = CMSampleBufferGetDataBuffer(buffer->get());
  ASSERT_NE(payload, nullptr);
  EXPECT_EQ(CMBlockBufferGetDataLength(payload), sample.data.size());
  const auto& audio = std::get<AudioInfo>(clip.info.format);
  const CMTime duration = CMSampleBufferGetDuration(buffer->get());
  EXPECT_NEAR(CMTimeGetSeconds(duration), 1024.0 / audio.sample_rate, 1e-6);
}

TEST(CoreMediaAudioTest, AdtsFramesLoseTheirHeader) {
  AudioClip clip = LoadAacClip();
  const auto format = CreateAudioFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const EncodedSample& raw = clip.samples[0];
  const size_t frame_length = raw.data.size() + 7;
  std::vector<uint8_t> adts = {
      0xFF,
      0xF1,
      0x50,
      static_cast<uint8_t>(0x80 | ((frame_length >> 11) & 0x03)),
      static_cast<uint8_t>((frame_length >> 3) & 0xFF),
      static_cast<uint8_t>(((frame_length & 0x07) << 5) | 0x1F),
      0xFC,
  };
  adts.insert(adts.end(), raw.data.span().begin(), raw.data.span().end());
  EncodedSample sample = raw;
  sample.data = SharedBytes::Adopt(std::move(adts));
  StreamInfo info = clip.info;
  info.aac_framing = AacFraming::kAdts;
  const auto buffer = CreateAudioSampleBuffer(sample, info, format->get());
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  CMBlockBufferRef payload = CMSampleBufferGetDataBuffer(buffer->get());
  ASSERT_NE(payload, nullptr);
  EXPECT_EQ(CMBlockBufferGetDataLength(payload), raw.data.size());
  sample.data = raw.data;
  EXPECT_FALSE(CreateAudioSampleBuffer(sample, info, format->get()).ok());
}

void ExpectSurroundFormat(CodecId codec, AudioFormatID format_id) {
  const auto format = CreateAudioFormatDescription(SyntheticInfo(codec, 48000, 6));
  ASSERT_TRUE(format.ok()) << format.status();
  const AudioStreamBasicDescription description = DescriptionOf(format->get());
  EXPECT_EQ(description.mFormatID, format_id);
  EXPECT_EQ(description.mChannelsPerFrame, 6U);
  EXPECT_EQ(description.mFramesPerPacket, 1536U);
  const AudioChannelLayout* layout =
      CMAudioFormatDescriptionGetChannelLayout(format->get(), nullptr);
  ASSERT_NE(layout, nullptr);
  EXPECT_EQ(layout->mChannelLayoutTag, kAudioChannelLayoutTag_MPEG_5_1_A);
}

TEST(CoreMediaAudioTest, SurroundCodecsGetFormatDescriptionsWithoutACookie) {
  ExpectSurroundFormat(CodecId::kAc3, kAudioFormatAC3);
  ExpectSurroundFormat(CodecId::kEac3, kAudioFormatEnhancedAC3);
}

TEST(CoreMediaAudioTest, SurroundSampleBuffersCarryOnePacket) {
  const StreamInfo info = SyntheticInfo(CodecId::kAc3, 48000, 6);
  const auto format = CreateAudioFormatDescription(info);
  ASSERT_TRUE(format.ok()) << format.status();
  EncodedSample sample;
  sample.data = SharedBytes::Adopt(std::vector<uint8_t>(768, 0x0B));
  sample.pts = Timestamp{.value = 96000, .time_base = Rational::Of(1, 48000)};
  const auto buffer = CreateAudioSampleBuffer(sample, info, format->get());
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  EXPECT_EQ(CMSampleBufferGetNumSamples(buffer->get()), 1);
  EXPECT_EQ(CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(buffer->get())), 2.0);
}

TEST(CoreMediaAudioTest, UnsupportedAndMalformedStreamsAreRejected) {
  EXPECT_EQ(CreateAudioFormatDescription(SyntheticInfo(CodecId::kOpus, 48000, 2)).status().code(),
            absl::StatusCode::kUnimplemented);
  EXPECT_EQ(CreateAudioFormatDescription(SyntheticInfo(CodecId::kAc3, 0, 2)).status().code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(CreateAudioFormatDescription(SyntheticInfo(CodecId::kAc3, 48000, 0)).status().code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(CreateAudioFormatDescription(SyntheticInfo(CodecId::kAac, 48000, 2)).status().code(),
            absl::StatusCode::kInvalidArgument);
  StreamInfo video;
  video.codec = CodecId::kAac;
  video.format = VideoInfo{};
  EXPECT_EQ(CreateAudioFormatDescription(video).status().code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(CoreMediaAudioTest, SampleBuffersRejectUnusableSamples) {
  const StreamInfo info = SyntheticInfo(CodecId::kAc3, 48000, 2);
  const auto format = CreateAudioFormatDescription(info);
  ASSERT_TRUE(format.ok()) << format.status();
  EncodedSample sample;
  sample.pts = Timestamp{.value = 0, .time_base = Rational::Of(1, 48000)};
  EXPECT_EQ(CreateAudioSampleBuffer(sample, info, format->get()).status().code(),
            absl::StatusCode::kInvalidArgument);
  sample.data = SharedBytes::Adopt(std::vector<uint8_t>(16, 1));
  EXPECT_EQ(CreateAudioSampleBuffer(sample, info, nullptr).status().code(),
            absl::StatusCode::kInvalidArgument);
  sample.pts = Timestamp();
  EXPECT_EQ(CreateAudioSampleBuffer(sample, info, format->get()).status().code(),
            absl::StatusCode::kInvalidArgument);
  sample.pts = Timestamp{.value = 0, .time_base = Rational::Of(1, 48000)};
  sample.encryption = EncryptionInfo{};
  EXPECT_EQ(CreateAudioSampleBuffer(sample, info, format->get()).status().code(),
            absl::StatusCode::kUnimplemented);
}

}
}
