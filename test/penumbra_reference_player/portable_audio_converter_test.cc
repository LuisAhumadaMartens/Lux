#include "penumbra/reference_player/portable_audio_converter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/reference_player/audio_channel_mixer.h"
#include "penumbra/reference_player/audio_converter_provider.h"

namespace penumbra {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr float kHalfPower = 0.70710678F;
constexpr uint64_t kFivePointOneMask = 0x3F;
constexpr uint64_t kStereoMask = 0x3;

struct Planar {
  std::array<std::vector<float>, DecodedAudioBuffer::kMaxPlanes> channels;

  [[nodiscard]] DecodedAudioBuffer Buffer(int32_t sample_rate,
                                          MediaTime time) const {
    DecodedAudioBuffer buffer;
    buffer.presentation_time = time;
    buffer.frame_count = static_cast<int32_t>(channels.front().size());
    buffer.sample_rate = sample_rate;
    buffer.channel_count = static_cast<int32_t>(std::ranges::count_if(
        channels, [](const auto& samples) { return !samples.empty(); }));
    buffer.format = SampleFormat::kF32Planar;
    std::ranges::transform(
        channels, buffer.planes.begin(), [](const auto& samples) {
          return reinterpret_cast<const uint8_t*>(samples.data());
        });
    return buffer;
  }
};

DecodedAudioBuffer Interleaved(const std::vector<float>& samples,
                               int32_t channels, int32_t sample_rate,
                               MediaTime time) {
  DecodedAudioBuffer buffer;
  buffer.presentation_time = time;
  buffer.frame_count = static_cast<int32_t>(samples.size()) / channels;
  buffer.sample_rate = sample_rate;
  buffer.channel_count = channels;
  buffer.format = SampleFormat::kF32;
  buffer.planes.at(0) = reinterpret_cast<const uint8_t*>(samples.data());
  return buffer;
}

PortableAudioConverterConfig Config(
    int32_t channels, PortableDownmixMode mode = PortableDownmixMode::kAuto,
    int32_t ramp_frames = 128) {
  PortableAudioConverterConfig config;
  config.output_channel_count = channels;
  config.downmix_mode = mode;
  config.rate_gain.gain_ramp_frames = ramp_frames;
  return config;
}

std::unique_ptr<PortableAudioConverter> MakeConverter(
    const PortableAudioConverterConfig& config) {
  auto converter = PortableAudioConverter::Create(config);
  if (!converter.ok()) {
    return nullptr;
  }
  return std::move(*converter);
}

std::vector<float> Tone(size_t frames, int32_t sample_rate, double frequency) {
  std::vector<float> samples(frames);
  for (size_t frame = 0; frame < frames; ++frame) {
    samples[frame] = static_cast<float>(
        0.4 * std::sin(2.0 * kPi * frequency * static_cast<double>(frame) /
                       static_cast<double>(sample_rate)));
  }
  return samples;
}

double DominantFrequency(const PortableConvertedAudio& audio) {
  constexpr size_t kWindowFrames = 4096;
  if (std::cmp_less(audio.frame_count, kWindowFrames)) {
    return 0.0;
  }
  const size_t start =
      (static_cast<size_t>(audio.frame_count) - kWindowFrames) / 2U;
  double maximum_power = 0.0;
  size_t maximum_bin = 0;
  for (size_t bin = 30; bin < kWindowFrames / 2; ++bin) {
    const double angle = 2.0 * kPi * static_cast<double>(bin) /
                         static_cast<double>(kWindowFrames);
    const double coefficient = 2.0 * std::cos(angle);
    double previous = 0.0;
    double previous_previous = 0.0;
    for (size_t frame = 0; frame < kWindowFrames; ++frame) {
      const size_t index =
          (start + frame) * static_cast<size_t>(audio.channel_count);
      const double current = static_cast<double>(audio.samples[index]) +
                             (coefficient * previous) - previous_previous;
      previous_previous = previous;
      previous = current;
    }
    const double power = (previous * previous) +
                         (previous_previous * previous_previous) -
                         (coefficient * previous * previous_previous);
    if (power > maximum_power) {
      maximum_power = power;
      maximum_bin = bin;
    }
  }
  return static_cast<double>(maximum_bin) * audio.sample_rate /
         static_cast<double>(kWindowFrames);
}

PortableConvertedAudio ConvertTone(double rate, bool preserves_pitch) {
  auto config = Config(2, PortableDownmixMode::kAuto, 0);
  config.rate_gain.preserves_pitch = preserves_pitch;
  auto converter = MakeConverter(config);
  if (converter == nullptr || !converter->SetTimeStretchRatio(rate).ok()) {
    return {};
  }
  const Planar planar{{Tone(48000, 48000, 1000.0), Tone(48000, 48000, 1000.0)}};
  auto converted =
      converter->Convert(planar.Buffer(48000, MediaTime::Zero()), kStereoMask);
  if (!converted.ok()) {
    return {};
  }
  const PortableConvertedAudio drained = converter->Drain();
  converted->samples.insert(converted->samples.end(), drained.samples.begin(),
                            drained.samples.end());
  converted->frame_count += drained.frame_count;
  return std::move(*converted);
}

constexpr size_t kDecoderFrames = 1024;
constexpr size_t kStreamFrames = kDecoderFrames * 48;

MediaTime TimeOfFrame(size_t frame) {
  return MediaTime::FromMicroseconds(static_cast<int64_t>(
      std::llround(static_cast<double>(frame) * 1e6 / 48000.0)));
}

struct Streamed {
  std::vector<float> samples;
  std::vector<PortableConvertedAudio> blocks;
};

void Append(Streamed& run, PortableConvertedAudio block) {
  run.samples.insert(run.samples.end(), block.samples.begin(),
                     block.samples.end());
  run.blocks.push_back(std::move(block));
}

Streamed ConvertStream(PortableAudioConverter& converter, size_t chunk_frames) {
  const std::vector<float> tone = Tone(kStreamFrames, 48000, 440.0);
  Streamed run;
  for (size_t frame = 0; frame < kStreamFrames; frame += chunk_frames) {
    const size_t count = std::min(chunk_frames, kStreamFrames - frame);
    const std::vector<float> chunk(
        tone.begin() + static_cast<std::ptrdiff_t>(frame),
        tone.begin() + static_cast<std::ptrdiff_t>(frame + count));
    const Planar planar{{chunk, chunk}};
    auto converted = converter.Convert(planar.Buffer(48000, TimeOfFrame(frame)),
                                       kStereoMask);
    if (!converted.ok()) {
      return {};
    }
    Append(run, std::move(*converted));
  }
  Append(run, converter.Drain());
  return run;
}

Streamed StreamAt(double rate, size_t chunk_frames) {
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kAuto, 0));
  if (converter == nullptr || !converter->SetTimeStretchRatio(rate).ok()) {
    return {};
  }
  return ConvertStream(*converter, chunk_frames);
}

double QuietestWindow(const std::vector<float>& samples) {
  constexpr size_t kSettle = 2000;
  constexpr size_t kWindow = 218;
  const size_t frames = samples.size() / 2U;
  double quietest = 1.0;
  for (size_t start = kSettle; start + kWindow + kSettle < frames;
       start += kWindow / 2) {
    double energy = 0.0;
    for (size_t frame = start; frame < start + kWindow; ++frame) {
      const double sample = samples[frame * 2U];
      energy += sample * sample;
    }
    quietest = std::min(quietest, std::sqrt(energy / kWindow));
  }
  return quietest;
}

std::array<float, 2> DownmixOneChannel(size_t channel, uint64_t mask,
                                       const DecodedAudioBuffer& prototype) {
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kStereo, 0));
  if (converter == nullptr) {
    return {-1.0F, -1.0F};
  }
  std::vector<float> samples(6, 0.0F);
  samples[channel] = 1.0F;
  DecodedAudioBuffer buffer = Interleaved(samples, 6, 48000, MediaTime::Zero());
  buffer.channel_layout = prototype.channel_layout;
  buffer.has_downmix_metadata = prototype.has_downmix_metadata;
  buffer.center_mix_level = prototype.center_mix_level;
  buffer.surround_mix_level = prototype.surround_mix_level;
  buffer.lfe_mix_level = prototype.lfe_mix_level;
  auto converted = converter->Convert(buffer, mask);
  if (!converted.ok() || converted->samples.size() != 2U) {
    return {-1.0F, -1.0F};
  }
  return {converted->samples[0], converted->samples[1]};
}

TEST(PortableAudioConverterTest, RoutesEachFivePointOneChannelWithBs775) {
  const DecodedAudioBuffer none;
  const std::array<std::array<float, 2>, 6> expected = {{
      {1.0F, 0.0F},
      {0.0F, 1.0F},
      {kHalfPower, kHalfPower},
      {0.0F, 0.0F},
      {kHalfPower, 0.0F},
      {0.0F, kHalfPower},
  }};
  for (size_t channel = 0; channel < expected.size(); ++channel) {
    const auto actual = DownmixOneChannel(channel, kFivePointOneMask, none);
    EXPECT_NEAR(actual[0], expected.at(channel).at(0), 1e-6)
        << "channel " << channel;
    EXPECT_NEAR(actual[1], expected.at(channel).at(1), 1e-6)
        << "channel " << channel;
  }
}

TEST(PortableAudioConverterTest, DownmixOmitsTheLfeChannel) {
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kAuto, 0));
  ASSERT_NE(converter, nullptr);
  const std::vector<float> samples = {0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F};
  auto converted = converter->Convert(
      Interleaved(samples, 6, 48000, MediaTime::Zero()), kFivePointOneMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(converted->channel_count, 2);
  EXPECT_FLOAT_EQ(converted->samples[0], 0.0F);
  EXPECT_FLOAT_EQ(converted->samples[1], 0.0F);
}

TEST(PortableAudioConverterTest, HonoursDownmixMetadata) {
  DecodedAudioBuffer metadata;
  metadata.has_downmix_metadata = true;
  metadata.center_mix_level = 0.5F;
  metadata.surround_mix_level = 0.25F;
  metadata.lfe_mix_level = 0.125F;
  EXPECT_NEAR(DownmixOneChannel(2, kFivePointOneMask, metadata)[0], 0.5F, 1e-6);
  EXPECT_NEAR(DownmixOneChannel(2, kFivePointOneMask, metadata)[1], 0.5F, 1e-6);
  EXPECT_NEAR(DownmixOneChannel(3, kFivePointOneMask, metadata)[0], 0.125F,
              1e-6);
  EXPECT_NEAR(DownmixOneChannel(3, kFivePointOneMask, metadata)[1], 0.125F,
              1e-6);
  EXPECT_NEAR(DownmixOneChannel(4, kFivePointOneMask, metadata)[0], 0.25F,
              1e-6);
  EXPECT_NEAR(DownmixOneChannel(5, kFivePointOneMask, metadata)[1], 0.25F,
              1e-6);
}

TEST(PortableAudioConverterTest, IgnoresOutOfRangeDownmixMetadata) {
  DecodedAudioBuffer metadata;
  metadata.has_downmix_metadata = true;
  metadata.center_mix_level = 3.0F;
  metadata.surround_mix_level = std::nanf("");
  metadata.lfe_mix_level = -1.0F;
  EXPECT_NEAR(DownmixOneChannel(2, kFivePointOneMask, metadata)[0], kHalfPower,
              1e-6);
  EXPECT_NEAR(DownmixOneChannel(4, kFivePointOneMask, metadata)[0], kHalfPower,
              1e-6);
  EXPECT_NEAR(DownmixOneChannel(3, kFivePointOneMask, metadata)[0], 0.0F, 1e-6);
}

TEST(PortableAudioConverterTest, FollowsTheOpusFamilyOneChannelOrder) {
  DecodedAudioBuffer prototype;
  prototype.channel_layout = {
      AudioChannel::kFrontLeft,  AudioChannel::kFrontCenter,
      AudioChannel::kFrontRight, AudioChannel::kSideLeft,
      AudioChannel::kSideRight,  AudioChannel::kLowFrequency,
      AudioChannel::kUnknown,    AudioChannel::kUnknown};
  const std::array<std::array<float, 2>, 6> expected = {{
      {1.0F, 0.0F},
      {kHalfPower, kHalfPower},
      {0.0F, 1.0F},
      {kHalfPower, 0.0F},
      {0.0F, kHalfPower},
      {0.0F, 0.0F},
  }};
  for (size_t channel = 0; channel < expected.size(); ++channel) {
    const auto actual = DownmixOneChannel(channel, 0, prototype);
    EXPECT_NEAR(actual[0], expected.at(channel).at(0), 1e-6)
        << "channel " << channel;
    EXPECT_NEAR(actual[1], expected.at(channel).at(1), 1e-6)
        << "channel " << channel;
  }
}

TEST(PortableAudioConverterTest, ResolvesChannelPositions) {
  const std::array<AudioChannel, DecodedAudioBuffer::kMaxPlanes> no_layout{};
  auto five_one = ResolveChannelPositions(6, kFivePointOneMask, no_layout);
  ASSERT_TRUE(five_one.ok());
  EXPECT_EQ(*five_one,
            (std::vector<AudioChannel>{
                AudioChannel::kFrontLeft, AudioChannel::kFrontRight,
                AudioChannel::kFrontCenter, AudioChannel::kLowFrequency,
                AudioChannel::kBackLeft, AudioChannel::kBackRight}));
  auto default_seven_one = ResolveChannelPositions(8, 0, no_layout);
  ASSERT_TRUE(default_seven_one.ok());
  EXPECT_EQ(default_seven_one->size(), 8U);
  EXPECT_EQ(default_seven_one->at(6), AudioChannel::kSideLeft);
  EXPECT_FALSE(ResolveChannelPositions(6, 0x7, no_layout).ok());
  EXPECT_FALSE(ResolveChannelPositions(0, 0, no_layout).ok());
  EXPECT_FALSE(ResolveChannelPositions(9, 0, no_layout).ok());
  std::array<AudioChannel, DecodedAudioBuffer::kMaxPlanes> partial{};
  partial.at(0) = AudioChannel::kFrontLeft;
  EXPECT_FALSE(ResolveChannelPositions(2, 0, partial).ok());
}

TEST(PortableAudioConverterTest, InterleavesPlanarAndPassesInterleavedThrough) {
  auto converter = MakeConverter(Config(2));
  ASSERT_NE(converter, nullptr);
  const Planar planar{{{{0.1F, 0.2F, 0.3F}, {-0.1F, -0.2F, -0.3F}}}};
  auto converted =
      converter->Convert(planar.Buffer(44100, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(converted->sample_rate, 44100);
  EXPECT_EQ(converted->frame_count, 3);
  EXPECT_EQ(converted->samples,
            (std::vector<float>{0.1F, -0.1F, 0.2F, -0.2F, 0.3F, -0.3F}));
  const std::vector<float> interleaved = {0.5F, -0.5F, 0.25F, -0.25F};
  converted = converter->Convert(
      Interleaved(interleaved, 2, 44100, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(converted->samples, interleaved);
}

TEST(PortableAudioConverterTest, KeepsSurroundWhenTheOutputHasSixChannels) {
  auto converter = MakeConverter(Config(6));
  ASSERT_NE(converter, nullptr);
  const std::vector<float> samples = {1, 2, 3, 4, 5, 6};
  auto converted = converter->Convert(
      Interleaved(samples, 6, 48000, MediaTime::Zero()), kFivePointOneMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(converted->channel_count, 6);
  EXPECT_EQ(converted->samples, samples);
}

TEST(PortableAudioConverterTest, TimestampsAdvanceByTheConvertedFrames) {
  auto converter = MakeConverter(Config(2));
  ASSERT_NE(converter, nullptr);
  const Planar planar{
      {std::vector<float>(480, 0.1F), std::vector<float>(480, 0.1F)}};
  const MediaTime start = MediaTime::Zero() + TimeDelta::FromMilliseconds(1000);
  auto first = converter->Convert(planar.Buffer(48000, start), kStereoMask);
  ASSERT_TRUE(first.ok());
  EXPECT_EQ(first->presentation_time, start);
  auto second = converter->Convert(
      planar.Buffer(48000, start + TimeDelta::FromMilliseconds(10)),
      kStereoMask);
  ASSERT_TRUE(second.ok());
  EXPECT_EQ(second->presentation_time, start + TimeDelta::FromMilliseconds(10));
}

TEST(PortableAudioConverterTest, HalfRateDoublesTheDurationAndKeepsThePitch) {
  const auto converted = ConvertTone(0.5, true);
  EXPECT_NEAR(converted.frame_count, 96000, 960);
  EXPECT_NEAR(DominantFrequency(converted), 1000.0, 24.0);
}

TEST(PortableAudioConverterTest, DoubleRateHalvesTheDurationAndKeepsThePitch) {
  const auto converted = ConvertTone(2.0, true);
  EXPECT_NEAR(converted.frame_count, 24000, 240);
  EXPECT_NEAR(DominantFrequency(converted), 1000.0, 24.0);
}

TEST(PortableAudioConverterTest, ResamplingMovesThePitchWithTheRate) {
  const auto fast = ConvertTone(2.0, false);
  EXPECT_NEAR(fast.frame_count, 24000, 240);
  EXPECT_NEAR(DominantFrequency(fast), 2000.0, 24.0);
  const auto slow = ConvertTone(0.5, false);
  EXPECT_NEAR(slow.frame_count, 96000, 960);
  EXPECT_NEAR(DominantFrequency(slow), 500.0, 24.0);
}

TEST(PortableAudioConverterTest, NormalRateLeavesTheSamplesUntouched) {
  const auto converted = ConvertTone(1.0, true);
  ASSERT_EQ(converted.frame_count, 48000);
  const auto tone = Tone(48000, 48000, 1000.0);
  for (size_t frame = 0; frame < tone.size(); frame += 997U) {
    EXPECT_FLOAT_EQ(converted.samples[frame * 2U], tone[frame]);
  }
}

TEST(PortableAudioConverterTest, RatesOutsideTheAudibleRangeMuteTheAudio) {
  auto config = Config(2, PortableDownmixMode::kAuto, 0);
  config.rate_gain.minimum_audible_rate = 0.5;
  config.rate_gain.maximum_audible_rate = 2.0;
  auto converter = MakeConverter(config);
  ASSERT_NE(converter, nullptr);
  ASSERT_TRUE(converter->SetTimeStretchRatio(3.0).ok());
  const Planar planar{
      {std::vector<float>(1000, 0.5F), std::vector<float>(1000, 0.5F)}};
  auto converted =
      converter->Convert(planar.Buffer(48000, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(converted->frame_count, 1000);
  EXPECT_TRUE(std::all_of(converted->samples.begin(), converted->samples.end(),
                          [](float value) { return value == 0.0F; }));
}

TEST(PortableAudioConverterTest, GainRampSpansTheConfiguredFrames) {
  constexpr int32_t kRamp = 128;
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kAuto, kRamp));
  ASSERT_NE(converter, nullptr);
  ASSERT_TRUE(converter->SetVolume(0.5F).ok());
  const Planar planar{
      {std::vector<float>(512, 1.0F), std::vector<float>(512, 1.0F)}};
  auto converted =
      converter->Convert(planar.Buffer(48000, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(converted.ok());
  for (int32_t frame = 1; frame < kRamp; ++frame) {
    EXPECT_LT(converted->samples[static_cast<size_t>(frame) * 2U],
              converted->samples[(static_cast<size_t>(frame) - 1U) * 2U]);
  }
  EXPECT_GT(converted->samples[static_cast<size_t>(kRamp - 2) * 2U], 0.5F);
  EXPECT_FLOAT_EQ(converted->samples[static_cast<size_t>(kRamp - 1) * 2U],
                  0.5F);
  for (int32_t frame = kRamp; frame < 512; ++frame) {
    EXPECT_FLOAT_EQ(converted->samples[static_cast<size_t>(frame) * 2U], 0.5F);
  }
}

TEST(PortableAudioConverterTest, MutingRampsToSilence) {
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kAuto, 64));
  ASSERT_NE(converter, nullptr);
  converter->SetMuted(true);
  const Planar planar{
      {std::vector<float>(256, 1.0F), std::vector<float>(256, 1.0F)}};
  auto converted =
      converter->Convert(planar.Buffer(48000, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_GT(converted->samples[0], 0.9F);
  EXPECT_FLOAT_EQ(converted->samples.at(static_cast<size_t>(255) * 2), 0.0F);
}

TEST(PortableAudioConverterTest, ResetClearsRampAndTimeline) {
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kAuto, 128));
  ASSERT_NE(converter, nullptr);
  ASSERT_TRUE(converter->SetVolume(0.5F).ok());
  const Planar planar{
      {std::vector<float>(256, 1.0F), std::vector<float>(256, 1.0F)}};
  auto before =
      converter->Convert(planar.Buffer(48000, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(before.ok());
  ASSERT_GT(before->samples[0], 0.5F);
  const MediaTime later = MediaTime::Zero() + TimeDelta::FromSeconds(30);
  converter->Reset();
  auto after = converter->Convert(planar.Buffer(48000, later), kStereoMask);
  ASSERT_TRUE(after.ok());
  EXPECT_EQ(after->presentation_time, later);
  EXPECT_FLOAT_EQ(after->samples[0], 0.5F);
}

TEST(PortableAudioConverterTest, ResetDropsPendingBoundarySmoothing) {
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kAuto, 0));
  ASSERT_NE(converter, nullptr);
  const Planar high{
      {std::vector<float>(4096, 0.8F), std::vector<float>(4096, 0.8F)}};
  const Planar low{
      {std::vector<float>(4096, -0.8F), std::vector<float>(4096, -0.8F)}};
  ASSERT_TRUE(
      converter->Convert(high.Buffer(48000, MediaTime::Zero()), kStereoMask)
          .ok());
  ASSERT_TRUE(converter->SetTimeStretchRatio(1.5).ok());
  converter->Reset();
  auto converted =
      converter->Convert(low.Buffer(48000, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(converted.ok());
  ASSERT_FALSE(converted->samples.empty());
  EXPECT_NEAR(converted->samples[0], -0.8F, 1e-5);
}

TEST(PortableAudioConverterTest, SmoothsTheJoinWhenTheRateChanges) {
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kAuto, 0));
  ASSERT_NE(converter, nullptr);
  const Planar high{
      {std::vector<float>(512, 0.8F), std::vector<float>(512, 0.8F)}};
  const Planar low{
      {std::vector<float>(512, -0.8F), std::vector<float>(512, -0.8F)}};
  ASSERT_TRUE(
      converter->Convert(high.Buffer(48000, MediaTime::Zero()), kStereoMask)
          .ok());
  ASSERT_TRUE(converter->SetTimeStretchRatio(1.0).ok());
  converter->SetPreservesPitch(false);
  auto converted =
      converter->Convert(low.Buffer(48000, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_NEAR(converted->samples[0], 0.8F, 1e-5);
  EXPECT_NEAR(converted->samples.at(static_cast<size_t>(255) * 2), -0.8F, 1e-5);
}

TEST(PortableAudioConverterTest, RejectsInvalidInputAndConfiguration) {
  EXPECT_FALSE(PortableAudioConverter::Create(Config(0)).ok());
  EXPECT_FALSE(PortableAudioConverter::Create(Config(9)).ok());
  auto bad_volume = Config(2);
  bad_volume.rate_gain.volume = 2.0F;
  EXPECT_FALSE(PortableAudioConverter::Create(bad_volume).ok());
  auto bad_range = Config(2);
  bad_range.rate_gain.minimum_audible_rate = 0.1;
  EXPECT_FALSE(PortableAudioConverter::Create(bad_range).ok());

  auto none = MakeConverter(Config(2, PortableDownmixMode::kNone));
  ASSERT_NE(none, nullptr);
  const std::vector<float> six(6, 0.0F);
  EXPECT_FALSE(none->Convert(Interleaved(six, 6, 48000, MediaTime::Zero()),
                             kFivePointOneMask)
                   .ok());

  auto converter = MakeConverter(Config(2));
  ASSERT_NE(converter, nullptr);
  const std::vector<float> mono(4, 0.0F);
  EXPECT_FALSE(
      converter->Convert(Interleaved(mono, 1, 48000, MediaTime::Zero()), 0)
          .ok());
  const std::vector<float> stereo(4, 0.0F);
  DecodedAudioBuffer s16 = Interleaved(stereo, 2, 48000, MediaTime::Zero());
  s16.format = SampleFormat::kS16;
  EXPECT_FALSE(converter->Convert(s16, kStereoMask).ok());
  DecodedAudioBuffer missing = Interleaved(stereo, 2, 48000, MediaTime::Zero());
  missing.planes.at(0) = nullptr;
  EXPECT_FALSE(converter->Convert(missing, kStereoMask).ok());
  const DecodedAudioBuffer no_rate =
      Interleaved(stereo, 2, 0, MediaTime::Zero());
  EXPECT_FALSE(converter->Convert(no_rate, kStereoMask).ok());
  EXPECT_FALSE(converter->SetTimeStretchRatio(std::nan("")).ok());
  EXPECT_FALSE(converter->SetVolume(-1.0F).ok());
  EXPECT_FALSE(converter->SetDisplayResampleRatio(0.0).ok());
}

TEST(PortableAudioConverterTest, EmptyBuffersConvertToNothing) {
  auto converter = MakeConverter(Config(2));
  ASSERT_NE(converter, nullptr);
  DecodedAudioBuffer empty;
  empty.sample_rate = 48000;
  empty.channel_count = 2;
  empty.format = SampleFormat::kF32Planar;
  empty.presentation_time = MediaTime::Zero();
  auto converted = converter->Convert(empty, kStereoMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(converted->frame_count, 0);
  EXPECT_TRUE(converted->samples.empty());
}

StreamConfig AudioStream(uint32_t track_id, int32_t channels, uint64_t mask) {
  StreamConfig stream;
  stream.info.track_id = track_id;
  AudioInfo info;
  info.sample_rate = 48000;
  info.channel_count = channels;
  info.channel_mask = mask;
  info.sample_format = SampleFormat::kF32Planar;
  stream.info.format = info;
  return stream;
}

absl::StatusOr<ConvertedAudioBlock> ConvertBlock(
    PortableAudioConverterProvider& provider, size_t first_frame) {
  const std::vector<float> chunk = Tone(kDecoderFrames, 48000, 1000.0);
  const Planar planar{{chunk, chunk}};
  return provider.ConvertAudioBlock(
      AudioStream(1, 2, kStereoMask),
      planar.Buffer(48000, TimeOfFrame(first_frame)));
}

TEST(PortableAudioConverterProviderTest, ConvertsPlanarFloatForAStream) {
  PortableAudioConverterProvider provider;
  const Planar planar{{{{0.2F, 0.4F}, {0.6F, 0.8F}}}};
  auto converted = provider.ConvertAudio(
      AudioStream(1, 2, kStereoMask), planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(*converted, (std::vector<float>{0.2F, 0.6F, 0.4F, 0.8F}));
}

TEST(PortableAudioConverterProviderTest, KeepsSurroundWhenTheStreamIsSurround) {
  PortableAudioConverterProvider provider;
  const Planar planar{{{{0.1F}, {0.2F}, {0.3F}, {0.4F}, {0.5F}, {0.6F}}}};
  auto converted =
      provider.ConvertAudio(AudioStream(1, 6, kFivePointOneMask),
                            planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(*converted,
            (std::vector<float>{0.1F, 0.2F, 0.3F, 0.4F, 0.5F, 0.6F}));
}

TEST(PortableAudioConverterProviderTest, AppliesVolumeToExistingAndNewTracks) {
  PortableAudioConverterProvider provider;
  const Planar planar{
      {std::vector<float>(512, 1.0F), std::vector<float>(512, 1.0F)}};
  ASSERT_TRUE(provider.SetAudioVolume(0.5).ok());
  auto first = provider.ConvertAudio(AudioStream(1, 2, kStereoMask),
                                     planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(first.ok());
  EXPECT_FLOAT_EQ(first->back(), 0.5F);
  ASSERT_TRUE(provider.SetAudioVolume(0.25).ok());
  auto second = provider.ConvertAudio(AudioStream(1, 2, kStereoMask),
                                      planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(second.ok());
  EXPECT_FLOAT_EQ(second->back(), 0.25F);
}

TEST(PortableAudioConverterProviderTest, StretchesAtTheSelectedRate) {
  PortableAudioConverterProvider provider;
  ASSERT_TRUE(provider.SetAudioRate(2.0).ok());
  ASSERT_TRUE(provider.SetAudioPreservesPitch(true).ok());
  const Planar planar{{Tone(48000, 48000, 1000.0), Tone(48000, 48000, 1000.0)}};
  auto converted = provider.ConvertAudio(
      AudioStream(1, 2, kStereoMask), planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(converted.ok());
  auto drained = provider.DrainAudio(AudioStream(1, 2, kStereoMask),
                                     AudioDrainMode::kEndOfStream);
  ASSERT_TRUE(drained.ok());
  EXPECT_NEAR(
      static_cast<double>(converted->size() + drained->samples.size()) / 2.0,
      24240.0, 2.0);
}

TEST(PortableAudioConverterProviderTest, ZeroRateKeepsTheCurrentRate) {
  PortableAudioConverterProvider provider;
  ASSERT_TRUE(provider.SetAudioRate(2.0).ok());
  ASSERT_TRUE(provider.SetAudioRate(0.0).ok());
  const Planar planar{{Tone(48000, 48000, 1000.0), Tone(48000, 48000, 1000.0)}};
  auto converted = provider.ConvertAudio(
      AudioStream(1, 2, kStereoMask), planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(converted.ok());
  EXPECT_LT(converted->size(), 60000U);
}

TEST(PortableAudioConverterProviderTest, ValidatesTheRateRange) {
  PortableAudioConverterProvider provider;
  EXPECT_FALSE(provider.ConfigureAudioRateRange(0.1, 2.0).ok());
  EXPECT_FALSE(provider.ConfigureAudioRateRange(1.0, 5.0).ok());
  EXPECT_FALSE(provider.ConfigureAudioRateRange(2.0, 1.0).ok());
  ASSERT_TRUE(provider.ConfigureAudioRateRange(0.5, 2.0).ok());
  ASSERT_TRUE(provider.SetAudioRate(3.0).ok());
  const Planar planar{
      {std::vector<float>(512, 0.5F), std::vector<float>(512, 0.5F)}};
  auto converted = provider.ConvertAudio(
      AudioStream(1, 2, kStereoMask), planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(converted.ok());
  EXPECT_FLOAT_EQ(converted->back(), 0.0F);
  EXPECT_FLOAT_EQ(converted->at(converted->size() - 200U), 0.0F);
}

TEST(PortableAudioConverterProviderTest, RejectsNonAudioStreams) {
  PortableAudioConverterProvider provider;
  StreamConfig video;
  video.info.format = VideoInfo{};
  const Planar planar{{{{0.0F}, {0.0F}}}};
  EXPECT_FALSE(
      provider.ConvertAudio(video, planar.Buffer(48000, MediaTime::Zero()))
          .ok());
}

TEST(PortableAudioConverterProviderTest, ResetRestartsEveryConverter) {
  PortableAudioConverterProvider provider;
  ASSERT_TRUE(provider.SetAudioVolume(0.5).ok());
  const Planar planar{
      {std::vector<float>(256, 1.0F), std::vector<float>(256, 1.0F)}};
  auto before = provider.ConvertAudio(AudioStream(7, 2, kStereoMask),
                                      planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(before.ok());
  ASSERT_GT(before->front(), 0.5F);
  provider.ResetAudioConverters();
  auto after = provider.ConvertAudio(AudioStream(7, 2, kStereoMask),
                                     planar.Buffer(48000, MediaTime::Zero()));
  ASSERT_TRUE(after.ok());
  EXPECT_FLOAT_EQ(after->front(), 0.5F);
}

TEST(PortableAudioConverterTest, StretchedOutputDoesNotDependOnDecoderBuffers) {
  for (const double rate : {0.5, 1.5, 2.0}) {
    const Streamed small = StreamAt(rate, kDecoderFrames);
    const Streamed whole = StreamAt(rate, kStreamFrames);
    ASSERT_FALSE(whole.samples.empty()) << rate;
    EXPECT_EQ(small.samples, whole.samples) << rate;
  }
}

TEST(PortableAudioConverterTest, StretchingKeepsTheLevelAcrossBuffers) {
  const double unstretched =
      QuietestWindow(StreamAt(1.0, kDecoderFrames).samples);
  ASSERT_GT(unstretched, 0.25);
  for (const double rate : {0.5, 1.5, 2.0}) {
    const Streamed run = StreamAt(rate, kDecoderFrames);
    ASSERT_FALSE(run.samples.empty()) << rate;
    EXPECT_GT(QuietestWindow(run.samples), unstretched * 0.9) << rate;
  }
}

TEST(PortableAudioConverterTest, StretchedBlocksCoverTheMediaTimeline) {
  for (const double rate : {0.5, 1.5, 2.0}) {
    const Streamed run = StreamAt(rate, kDecoderFrames);
    MediaTime expected = MediaTime::Zero();
    for (const PortableConvertedAudio& block : run.blocks) {
      if (block.samples.empty()) {
        continue;
      }
      EXPECT_NEAR(static_cast<double>(
                      (block.presentation_time - expected).InMicroseconds()),
                  0.0, 2.0)
          << rate;
      expected = block.presentation_time + block.content_duration;
    }
    EXPECT_NEAR(
        static_cast<double>(expected.InMicroseconds()),
        static_cast<double>(TimeOfFrame(kStreamFrames).InMicroseconds()), 2.0)
        << rate;
  }
}

TEST(PortableAudioConverterTest, ReturningToNormalRatePlaysWhatIsHeld) {
  auto converter = MakeConverter(Config(2, PortableDownmixMode::kAuto, 0));
  ASSERT_NE(converter, nullptr);
  ASSERT_TRUE(converter->SetTimeStretchRatio(1.5).ok());
  const std::vector<float> chunk = Tone(kDecoderFrames, 48000, 1000.0);
  const Planar planar{{chunk, chunk}};
  auto held =
      converter->Convert(planar.Buffer(48000, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(held.ok());
  ASSERT_TRUE(converter->SetTimeStretchRatio(1.0).ok());
  auto handed_over = converter->Convert(
      planar.Buffer(48000, TimeOfFrame(kDecoderFrames)), kStereoMask);
  ASSERT_TRUE(handed_over.ok());
  EXPECT_GT(handed_over->frame_count, static_cast<int32_t>(kDecoderFrames));
  EXPECT_NEAR(
      static_cast<double>(
          (handed_over->presentation_time + handed_over->content_duration)
              .InMicroseconds()),
      static_cast<double>(TimeOfFrame(2 * kDecoderFrames).InMicroseconds()),
      2.0);
  EXPECT_EQ(converter->Drain().frame_count, 0);
}

TEST(PortableAudioConverterTest, NormalRateHoldsNothingToDrain) {
  auto converter = MakeConverter(Config(2));
  ASSERT_NE(converter, nullptr);
  EXPECT_EQ(converter->Drain().frame_count, 0);
  const std::vector<float> chunk = Tone(kDecoderFrames, 48000, 1000.0);
  const Planar planar{{chunk, chunk}};
  auto converted =
      converter->Convert(planar.Buffer(48000, MediaTime::Zero()), kStereoMask);
  ASSERT_TRUE(converted.ok());
  EXPECT_EQ(converted->content_duration, TimeDelta::Zero());
  const PortableConvertedAudio drained = converter->Drain();
  EXPECT_EQ(drained.frame_count, 0);
  EXPECT_TRUE(drained.samples.empty());
}

TEST(PortableAudioConverterProviderTest, ReportsNoSpanAtNormalRate) {
  PortableAudioConverterProvider provider;
  auto block = ConvertBlock(provider, 0);
  ASSERT_TRUE(block.ok()) << block.status();
  EXPECT_EQ(block->samples.size(), kDecoderFrames * 2U);
  EXPECT_TRUE(block->content_start.is_unknown());
  EXPECT_EQ(block->content_duration, TimeDelta::Zero());
}

TEST(PortableAudioConverterProviderTest, DrainsTheStretcherAtEndOfStream) {
  PortableAudioConverterProvider provider;
  ASSERT_TRUE(provider.SetAudioRate(2.0).ok());
  TimeDelta covered = TimeDelta::Zero();
  for (size_t index = 0; index < 8; ++index) {
    auto block = ConvertBlock(provider, index * kDecoderFrames);
    ASSERT_TRUE(block.ok()) << block.status();
    covered = covered + block->content_duration;
  }
  auto drained = provider.DrainAudio(AudioStream(1, 2, kStereoMask),
                                     AudioDrainMode::kEndOfStream);
  ASSERT_TRUE(drained.ok()) << drained.status();
  EXPECT_FALSE(drained->samples.empty());
  covered = covered + drained->content_duration;
  EXPECT_NEAR(
      static_cast<double>(covered.InMicroseconds()),
      static_cast<double>(TimeOfFrame(8 * kDecoderFrames).InMicroseconds()),
      8.0);
}

TEST(PortableAudioConverterProviderTest, ADiscontinuityStartsANewSpan) {
  PortableAudioConverterProvider provider;
  ASSERT_TRUE(provider.SetAudioRate(1.5).ok());
  auto first = ConvertBlock(provider, 0);
  ASSERT_TRUE(first.ok()) << first.status();
  ASSERT_FALSE(first->samples.empty());
  EXPECT_EQ(first->content_start, MediaTime::Zero());
  auto drained = provider.DrainAudio(AudioStream(1, 2, kStereoMask),
                                     AudioDrainMode::kDiscontinuity);
  ASSERT_TRUE(drained.ok()) << drained.status();
  EXPECT_FALSE(drained->samples.empty());
  EXPECT_EQ(drained->content_start,
            MediaTime::Zero() + first->content_duration);
  constexpr size_t kLater = 480000;
  auto block = ConvertBlock(provider, kLater);
  for (size_t index = 1; block.ok() && block->samples.empty(); ++index) {
    ASSERT_LT(index, 8U);
    block = ConvertBlock(provider, kLater + (index * kDecoderFrames));
  }
  ASSERT_TRUE(block.ok()) << block.status();
  EXPECT_EQ(block->content_start, TimeOfFrame(kLater));
}

TEST(PortableAudioConverterProviderTest, ResetDropsHeldAudio) {
  PortableAudioConverterProvider provider;
  ASSERT_TRUE(provider.SetAudioRate(0.5).ok());
  ASSERT_TRUE(ConvertBlock(provider, 0).ok());
  provider.ResetAudioConverters();
  auto drained = provider.DrainAudio(AudioStream(1, 2, kStereoMask),
                                     AudioDrainMode::kEndOfStream);
  ASSERT_TRUE(drained.ok()) << drained.status();
  EXPECT_TRUE(drained->samples.empty());
}

TEST(PortableAudioConverterProviderTest, DrainingAnUnknownTrackIsEmpty) {
  PortableAudioConverterProvider provider;
  auto drained = provider.DrainAudio(AudioStream(1, 2, kStereoMask),
                                     AudioDrainMode::kEndOfStream);
  ASSERT_TRUE(drained.ok()) << drained.status();
  EXPECT_TRUE(drained->samples.empty());
  EXPECT_TRUE(drained->content_start.is_unknown());
}

}
}
