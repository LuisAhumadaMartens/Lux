#include <AudioToolbox/AudioToolbox.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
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
#include "umbra/demux/packed_audio_demuxer.h"

namespace penumbra::apple {
namespace {

struct AudioClip {
  StreamInfo info;
  std::vector<EncodedSample> samples;
};

template <typename Demuxer = umbra::demux::Mp4Demuxer>
AudioClip DemuxAudioClip(const std::string& path, std::optional<uint32_t> track_id = std::nullopt) {
  std::ifstream file(path, std::ios::binary);
  EXPECT_TRUE(file.is_open());
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  umbra::demux::test::RecordingOutput output;
  Demuxer demuxer(output);
  const auto result = umbra::demux::test::DriveBytes(demuxer, bytes, 4096);
  EXPECT_TRUE(result.status.ok()) << result.status;
  AudioClip clip;
  for (const StreamInfo& stream : output.streams) {
    if (std::holds_alternative<AudioInfo>(stream.format) &&
        (!track_id.has_value() || *track_id == stream.track_id)) {
      clip.info = stream;
      clip.samples = output.SamplesOf(stream.track_id);
      break;
    }
  }
  EXPECT_FALSE(clip.samples.empty());
  return clip;
}

template <typename Demuxer = umbra::demux::Mp4Demuxer>
AudioClip LoadAudioClip(const std::string& name) {
  return DemuxAudioClip<Demuxer>(std::string(LUX_DECODE_FIXTURE_DIR) + "/" + name);
}

AudioClip LoadAacClip() { return LoadAudioClip("aac_lc.m4a"); }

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

AudioStreamBasicDescription FloatOutputFor(const AudioStreamBasicDescription& input) {
  return AudioStreamBasicDescription{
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

struct ClipFeed {
  const std::vector<EncodedSample>* samples;
  size_t next;
  std::vector<uint8_t> data;
  AudioStreamPacketDescription description;
};

OSStatus ProvideClipPacket([[maybe_unused]] AudioConverterRef converter, UInt32* packets,
                           AudioBufferList* list, AudioStreamPacketDescription** descriptions,
                           void* user_data) {
  auto* feed = static_cast<ClipFeed*>(user_data);
  if (feed->next == feed->samples->size()) {
    *packets = 0;
    return noErr;
  }
  const SharedBytes& bytes = (*feed->samples)[feed->next++].data;
  feed->data.assign(bytes.span().begin(), bytes.span().end());
  feed->description = {.mStartOffset = 0,
                       .mVariableFramesInPacket = 0,
                       .mDataByteSize = static_cast<UInt32>(feed->data.size())};
  list->mNumberBuffers = 1;
  list->mBuffers[0].mData = feed->data.data();
  list->mBuffers[0].mDataByteSize = feed->description.mDataByteSize;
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
  const AudioStreamBasicDescription output = FloatOutputFor(input);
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

struct PcmCase {
  const char* name;
  SampleFormat format;
  UInt32 bits;
  AudioFormatFlags flags;
};

class CoreMediaPcmTest : public testing::TestWithParam<PcmCase> {};

TEST_P(CoreMediaPcmTest, InterleavedFormatDescriptionCarriesTheFrameLayout) {
  const PcmCase& expected = GetParam();
  StreamInfo info = SyntheticInfo(CodecId::kPcm, 48000, 2);
  std::get<AudioInfo>(info.format).sample_format = expected.format;
  const auto format = CreateAudioFormatDescription(info);
  ASSERT_TRUE(format.ok()) << format.status();
  const AudioStreamBasicDescription description = DescriptionOf(format->get());
  EXPECT_EQ(description.mFormatID, kAudioFormatLinearPCM);
  EXPECT_EQ(description.mBitsPerChannel, expected.bits);
  EXPECT_EQ(description.mFormatFlags, expected.flags | kAudioFormatFlagIsPacked);
  EXPECT_EQ(description.mChannelsPerFrame, 2U);
  EXPECT_EQ(description.mBytesPerFrame, expected.bits / 4);
  EXPECT_EQ(description.mBytesPerPacket, description.mBytesPerFrame);
  EXPECT_EQ(description.mFramesPerPacket, 1U);
}

INSTANTIATE_TEST_SUITE_P(
    Canonical, CoreMediaPcmTest,
    testing::Values(
        PcmCase{.name = "Unsigned8", .format = SampleFormat::kU8, .bits = 8, .flags = 0},
        PcmCase{.name = "Signed16",
                .format = SampleFormat::kS16,
                .bits = 16,
                .flags = kAudioFormatFlagIsSignedInteger},
        PcmCase{.name = "Signed32",
                .format = SampleFormat::kS32,
                .bits = 32,
                .flags = kAudioFormatFlagIsSignedInteger},
        PcmCase{.name = "Float32",
                .format = SampleFormat::kF32,
                .bits = 32,
                .flags = kAudioFormatFlagIsFloat}),
    [](const testing::TestParamInfo<PcmCase>& info) { return std::string(info.param.name); });

TEST(CoreMediaAudioTest, PcmRejectsPlanarFormats) {
  StreamInfo info = SyntheticInfo(CodecId::kPcm, 48000, 2);
  std::get<AudioInfo>(info.format).sample_format = SampleFormat::kS16Planar;
  EXPECT_EQ(CreateAudioFormatDescription(info).status().code(), absl::StatusCode::kUnimplemented);
}

TEST(CoreMediaAudioTest, PcmFromQuickTimeRetainsEveryFrameAndItsBytes) {
  const AudioClip clip = DemuxAudioClip(std::string(LUX_FALLBACK_FIXTURE_DIR) + "/lossless.mov", 3);
  ASSERT_EQ(clip.info.codec, CodecId::kPcm);
  ASSERT_EQ(std::get<AudioInfo>(clip.info.format).sample_format, SampleFormat::kS16);
  const auto format = CreateAudioFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  ASSERT_EQ(clip.samples.size(), 1U);
  EncodedSample sample = clip.samples.front();
  const auto buffer = CreateAudioSampleBuffer(sample, clip.info, format->get());
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  EXPECT_EQ(CMSampleBufferGetNumSamples(buffer->get()), 32);
  EXPECT_EQ(CMTimeCompare(CMSampleBufferGetDuration(buffer->get()), CMTimeMake(32, 8000)), 0);
  EXPECT_EQ(CMTimeCompare(CMSampleBufferGetPresentationTimeStamp(buffer->get()),
                          ToCoreMediaTime(sample.pts)),
            0);
  CMBlockBufferRef data = CMSampleBufferGetDataBuffer(buffer->get());
  ASSERT_NE(data, nullptr);
  ASSERT_EQ(CMBlockBufferGetDataLength(data), sample.data.size());
  std::vector<uint8_t> bytes(sample.data.size());
  ASSERT_EQ(CMBlockBufferCopyDataBytes(data, 0, bytes.size(), bytes.data()), noErr);
  EXPECT_TRUE(std::ranges::equal(bytes, sample.data.span()));
  const AudioStreamBasicDescription input = DescriptionOf(format->get());
  const AudioStreamBasicDescription output = FloatOutputFor(input);
  AudioConverterRef converter = nullptr;
  ASSERT_EQ(AudioConverterNew(&input, &output, &converter), noErr);
  std::array<float, 64> pcm{};
  UInt32 output_size = sizeof(pcm);
  const OSStatus decoded = AudioConverterConvertBuffer(converter, static_cast<UInt32>(bytes.size()),
                                                       bytes.data(), &output_size, pcm.data());
  AudioConverterDispose(converter);
  ASSERT_EQ(decoded, noErr);
  EXPECT_EQ(output_size, sizeof(pcm));
  EXPECT_TRUE(
      std::ranges::any_of(pcm, [](float value) noexcept { return std::abs(value) > 0.001F; }));

  sample.data = SharedBytes::Copy(sample.data.span().first(3));
  EXPECT_EQ(CreateAudioSampleBuffer(sample, clip.info, format->get()).status().code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(CoreMediaAudioTest, AlacFromMp4DecodesAndKeepsTheShortFinalPacket) {
  const AudioClip clip = LoadAudioClip("alac.m4a");
  ASSERT_EQ(clip.info.codec, CodecId::kAlac);
  ASSERT_FALSE(clip.samples.empty());
  const auto format = CreateAudioFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const AudioStreamBasicDescription input = DescriptionOf(format->get());
  EXPECT_EQ(input.mFormatID, kAudioFormatAppleLossless);
  ASSERT_EQ(input.mFramesPerPacket, 4096U);

  const EncodedSample& sample = clip.samples.back();
  const auto buffer = CreateAudioSampleBuffer(sample, clip.info, format->get());
  ASSERT_TRUE(buffer.ok()) << buffer.status();
  EXPECT_EQ(CMSampleBufferGetNumSamples(buffer->get()), 1);
  EXPECT_EQ(CMTimeCompare(CMSampleBufferGetDuration(buffer->get()), CMTimeMake(2944, 48000)), 0);
  AudioStreamPacketDescription packet{};
  ASSERT_EQ(CMSampleBufferGetAudioStreamPacketDescriptions(buffer->get(), sizeof(packet), &packet,
                                                           nullptr),
            noErr);
  EXPECT_EQ(packet.mDataByteSize, sample.data.size());

  const AudioStreamBasicDescription output = FloatOutputFor(input);
  AudioConverterRef converter = nullptr;
  ASSERT_EQ(AudioConverterNew(&input, &output, &converter), noErr);
  size_t cookie_size = 0;
  const void* cookie = CMAudioFormatDescriptionGetMagicCookie(format->get(), &cookie_size);
  ASSERT_NE(cookie, nullptr);
  ASSERT_EQ(cookie_size, 24U);
  ASSERT_EQ(AudioConverterSetProperty(converter, kAudioConverterDecompressionMagicCookie,
                                      static_cast<UInt32>(cookie_size), cookie),
            noErr);
  PacketFeed feed = {.data = {sample.data.span().begin(), sample.data.span().end()},
                     .size = static_cast<UInt32>(sample.data.size()),
                     .consumed = false,
                     .description = {}};
  std::vector<float> pcm(size_t{input.mFramesPerPacket} * input.mChannelsPerFrame);
  AudioBufferList list = {};
  list.mNumberBuffers = 1;
  list.mBuffers[0].mNumberChannels = input.mChannelsPerFrame;
  list.mBuffers[0].mDataByteSize = static_cast<UInt32>(pcm.size() * sizeof(float));
  list.mBuffers[0].mData = pcm.data();
  UInt32 frames = input.mFramesPerPacket;
  const OSStatus decoded =
      AudioConverterFillComplexBuffer(converter, ProvidePacket, &feed, &frames, &list, nullptr);
  AudioConverterDispose(converter);
  ASSERT_EQ(decoded, noErr);
  EXPECT_EQ(frames, 2944U);
  EXPECT_TRUE(
      std::ranges::any_of(pcm, [](float value) noexcept { return std::abs(value) > 0.05F; }));
}

TEST(CoreMediaAudioTest, AlacRejectsAMissingOrMismatchedConfiguration) {
  StreamInfo info = SyntheticInfo(CodecId::kAlac, 48000, 2);
  EXPECT_FALSE(CreateAudioFormatDescription(info).ok());

  info = LoadAudioClip("alac.m4a").info;
  std::get<AudioInfo>(info.format).sample_rate = 44100;
  EXPECT_EQ(CreateAudioFormatDescription(info).status().code(), absl::StatusCode::kInvalidArgument);
}

struct Mp3Case {
  const char* name;
  const char* file;
  int32_t sample_rate;
  int32_t channels;
  UInt32 frames_per_packet;
};

class CoreMediaMp3Test : public testing::TestWithParam<Mp3Case> {};

TEST_P(CoreMediaMp3Test, FormatDescriptionCarriesTheLayerThreeFrameLength) {
  const Mp3Case& expected = GetParam();
  const AudioClip clip = LoadAudioClip(expected.file);
  ASSERT_EQ(clip.info.codec, CodecId::kMp3);
  const auto format = CreateAudioFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  const AudioStreamBasicDescription description = DescriptionOf(format->get());
  EXPECT_EQ(description.mFormatID, kAudioFormatMPEGLayer3);
  EXPECT_EQ(description.mSampleRate, static_cast<double>(expected.sample_rate));
  EXPECT_EQ(description.mChannelsPerFrame, static_cast<UInt32>(expected.channels));
  EXPECT_EQ(description.mFramesPerPacket, expected.frames_per_packet);
  size_t cookie_size = 0;
  EXPECT_EQ(CMAudioFormatDescriptionGetMagicCookie(format->get(), &cookie_size), nullptr);
}

TEST_P(CoreMediaMp3Test, SampleBuffersLastOneFrame) {
  const Mp3Case& expected = GetParam();
  const AudioClip clip = LoadAudioClip(expected.file);
  const auto format = CreateAudioFormatDescription(clip.info);
  ASSERT_TRUE(format.ok()) << format.status();
  for (const EncodedSample& sample : clip.samples) {
    const auto buffer = CreateAudioSampleBuffer(sample, clip.info, format->get());
    ASSERT_TRUE(buffer.ok()) << buffer.status();
    EXPECT_EQ(CMSampleBufferGetNumSamples(buffer->get()), 1);
    EXPECT_EQ(CMTimeCompare(CMSampleBufferGetPresentationTimeStamp(buffer->get()),
                            ToCoreMediaTime(sample.pts)),
              0);
    EXPECT_NEAR(CMTimeGetSeconds(CMSampleBufferGetDuration(buffer->get())),
                static_cast<double>(expected.frames_per_packet) / expected.sample_rate, 1e-9);
    CMBlockBufferRef payload = CMSampleBufferGetDataBuffer(buffer->get());
    ASSERT_NE(payload, nullptr);
    EXPECT_EQ(CMBlockBufferGetDataLength(payload), sample.data.size());
  }
}

testing::AssertionResult DecodesAudio(const AudioClip& clip, uint32_t frames_per_packet) {
  if (clip.samples.size() < 3) {
    return testing::AssertionFailure() << "expected at least three packets";
  }
  const auto format = CreateAudioFormatDescription(clip.info);
  if (!format.ok()) {
    return testing::AssertionFailure() << format.status();
  }
  const AudioStreamBasicDescription input = DescriptionOf(format->get());
  const AudioStreamBasicDescription output = FloatOutputFor(input);
  AudioConverterRef converter = nullptr;
  OSStatus status = AudioConverterNew(&input, &output, &converter);
  if (status != noErr) {
    return testing::AssertionFailure() << "AudioConverterNew failed: " << status;
  }
  size_t decoded = 0;
  bool finite = true;
  std::vector<float> peaks(input.mChannelsPerFrame, 0.0F);
  std::vector<float> pcm(size_t{frames_per_packet} * input.mChannelsPerFrame);
  ClipFeed feed = {.samples = &clip.samples, .next = 0, .data = {}, .description = {}};
  UInt32 frames = 0;
  do {
    AudioBufferList list = {};
    list.mNumberBuffers = 1;
    list.mBuffers[0].mNumberChannels = input.mChannelsPerFrame;
    list.mBuffers[0].mDataByteSize = static_cast<UInt32>(pcm.size() * sizeof(float));
    list.mBuffers[0].mData = pcm.data();
    frames = frames_per_packet;
    status = AudioConverterFillComplexBuffer(converter, ProvideClipPacket, &feed, &frames, &list,
                                             nullptr);
    if (status != noErr) {
      break;
    }
    decoded += frames;
    for (size_t index = 0; index < size_t{frames} * input.mChannelsPerFrame; ++index) {
      const float sample = pcm[index];
      finite = finite && std::isfinite(sample);
      float& peak = peaks[index % peaks.size()];
      peak = std::max(peak, std::abs(sample));
    }
  } while (frames > 0);
  AudioConverterDispose(converter);
  if (status != noErr) {
    return testing::AssertionFailure() << "AudioConverterFillComplexBuffer failed: " << status;
  }
  if (feed.next != clip.samples.size()) {
    return testing::AssertionFailure()
           << "consumed " << feed.next << " of " << clip.samples.size() << " packets";
  }
  const auto minimum_frames = (clip.samples.size() - 2) * frames_per_packet;
  const auto maximum_frames = clip.samples.size() * frames_per_packet;
  if (decoded < minimum_frames || decoded > maximum_frames) {
    return testing::AssertionFailure() << "decoded " << decoded << " frames, expected "
                                       << minimum_frames << " to " << maximum_frames;
  }
  if (!finite) {
    return testing::AssertionFailure() << "decoded PCM contains a non-finite sample";
  }
  for (size_t channel = 0; channel < peaks.size(); ++channel) {
    if (peaks[channel] <= 0.05F || peaks[channel] >= 0.5F) {
      return testing::AssertionFailure() << "decoded channel " << channel << " peak "
                                         << peaks[channel] << " outside (0.05, 0.5)";
    }
  }
  return testing::AssertionSuccess();
}

TEST_P(CoreMediaMp3Test, SamplesDecodeThroughTheFormatDescription) {
  const Mp3Case& expected = GetParam();
  EXPECT_TRUE(DecodesAudio(LoadAudioClip(expected.file), expected.frames_per_packet));
}

INSTANTIATE_TEST_SUITE_P(Versions, CoreMediaMp3Test,
                         testing::Values(Mp3Case{.name = "Mpeg1InQuickTime",
                                                 .file = "mp3_48k.mov",
                                                 .sample_rate = 48000,
                                                 .channels = 2,
                                                 .frames_per_packet = 1152},
                                         Mp3Case{.name = "Mpeg2InMp4",
                                                 .file = "mp3_22k.mp4",
                                                 .sample_rate = 22050,
                                                 .channels = 1,
                                                 .frames_per_packet = 576},
                                         Mp3Case{.name = "Mpeg25InQuickTime",
                                                 .file = "mp3_8k.mov",
                                                 .sample_rate = 8000,
                                                 .channels = 1,
                                                 .frames_per_packet = 576}),
                         [](const testing::TestParamInfo<Mp3Case>& info) {
                           return std::string(info.param.name);
                         });

TEST(CoreMediaAudioTest, Mp3FrameLengthHalvesBelowTheMpeg1SampleRates) {
  for (const auto& [sample_rate, frames] :
       {std::pair<int32_t, UInt32>{44100, 1152}, {32000, 1152}, {24000, 576}, {11025, 576}}) {
    const auto format = CreateAudioFormatDescription(SyntheticInfo(CodecId::kMp3, sample_rate, 2));
    ASSERT_TRUE(format.ok()) << format.status();
    EXPECT_EQ(DescriptionOf(format->get()).mFramesPerPacket, frames) << sample_rate;
  }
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

TEST(CoreMediaAudioTest, Ac3SamplesDecodeThroughTheFormatDescription) {
  const auto clip = LoadAudioClip<umbra::demux::Ac3Demuxer>("ac3.ac3");
  ASSERT_EQ(clip.info.codec, CodecId::kAc3);
  ASSERT_EQ(std::get<AudioInfo>(clip.info.format).channel_count, 2);
  EXPECT_TRUE(DecodesAudio(clip, 1536));
}

TEST(CoreMediaAudioTest, Eac3SamplesDecodeThroughTheFormatDescription) {
  const auto clip = LoadAudioClip<umbra::demux::Eac3Demuxer>("eac3.eac3");
  ASSERT_EQ(clip.info.codec, CodecId::kEac3);
  ASSERT_EQ(std::get<AudioInfo>(clip.info.format).channel_count, 2);
  EXPECT_TRUE(DecodesAudio(clip, 1536));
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
