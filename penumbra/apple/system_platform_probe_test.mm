#include "penumbra/apple/system_platform_probe.h"

#import <AVFoundation/AVFoundation.h>
#import <TargetConditionals.h>
#import <VideoToolbox/VideoToolbox.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/apple/capability_provider.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

std::vector<uint8_t> ReadFixture(const std::string& name) {
  std::ifstream file(std::string(LUX_DECODE_FIXTURE_DIR) + "/" + name, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

uint32_t ReadBigEndian(const std::vector<uint8_t>& file, size_t offset) {
  return (uint32_t{file[offset]} << 24) | (uint32_t{file[offset + 1]} << 16) |
         (uint32_t{file[offset + 2]} << 8) | uint32_t{file[offset + 3]};
}

std::vector<uint8_t> FindRecord(const std::vector<uint8_t>& file, const std::string& atom) {
  for (size_t index = 4; index + 4 <= file.size(); ++index) {
    const std::string name(file.begin() + static_cast<std::ptrdiff_t>(index),
                           file.begin() + static_cast<std::ptrdiff_t>(index + 4));
    if (name != atom) {
      continue;
    }
    const size_t size = ReadBigEndian(file, index - 4);
    if (size < 8 || index - 4 + size > file.size()) {
      continue;
    }
    return {file.begin() + static_cast<std::ptrdiff_t>(index + 4),
            file.begin() + static_cast<std::ptrdiff_t>(index - 4 + size)};
  }
  return {};
}

StreamInfo StreamFor(CodecId codec, const std::string& fixture, const std::string& atom,
                     int32_t width, int32_t height) {
  StreamInfo stream;
  stream.codec = codec;
  const std::vector<uint8_t> record = FindRecord(ReadFixture(fixture), atom);
  EXPECT_FALSE(record.empty()) << fixture;
  stream.codec_config = SharedBytes::Copy(record);
  VideoInfo video;
  video.coded_width = width;
  video.coded_height = height;
  video.display_width = width;
  video.display_height = height;
  stream.format = video;
  return stream;
}

TEST(SystemPlatformProbeTest, HardwareSupportMatchesVideoToolbox) {
  const SystemPlatformProbe probe;
  EXPECT_EQ(probe.IsHardwareDecodeSupported(CodecId::kH264),
            VTIsHardwareDecodeSupported(kCMVideoCodecType_H264) != 0);
  EXPECT_EQ(probe.IsHardwareDecodeSupported(CodecId::kHevc),
            VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC) != 0);
  EXPECT_FALSE(probe.IsHardwareDecodeSupported(CodecId::kTheora));
  EXPECT_FALSE(probe.IsHardwareDecodeSupported(CodecId::kAac));
}

TEST(SystemPlatformProbeTest, H264FixtureCreatesASession) {
  const SystemPlatformProbe probe;
  const DecodeSessionKind kind = probe.ProbeDecodeSession(
      StreamFor(CodecId::kH264, "h264_high_bframes.mp4", "avcC", 320, 240));
  EXPECT_TRUE(kind == DecodeSessionKind::kHardware || kind == DecodeSessionKind::kSoftware)
      << static_cast<int>(kind);
  if (!probe.IsHardwareDecodeSupported(CodecId::kH264)) {
    EXPECT_EQ(kind, DecodeSessionKind::kSoftware);
  }
}

TEST(SystemPlatformProbeTest, HevcFixtureCreatesASession) {
  const SystemPlatformProbe probe;
  const DecodeSessionKind kind = probe.ProbeDecodeSession(
      StreamFor(CodecId::kHevc, "hevc_main_bframes.mp4", "hvcC", 320, 240));
  EXPECT_TRUE(kind == DecodeSessionKind::kHardware || kind == DecodeSessionKind::kSoftware)
      << static_cast<int>(kind);
}

TEST(SystemPlatformProbeTest, Av1NeverUsesASoftwareSession) {
  const SystemPlatformProbe probe;
  const DecodeSessionKind kind =
      probe.ProbeDecodeSession(StreamFor(CodecId::kAv1, "av1_main.mp4", "av1C", 320, 240));
  EXPECT_NE(kind, DecodeSessionKind::kSoftware);
  EXPECT_NE(kind, DecodeSessionKind::kUnknown);
}

TEST(SystemPlatformProbeTest, MissingConfigOrSizeCannotBeProbed) {
  const SystemPlatformProbe probe;
  const StreamInfo stream = StreamFor(CodecId::kH264, "h264_high_bframes.mp4", "avcC", 320, 240);
  StreamInfo no_config = stream;
  no_config.codec_config = SharedBytes();
  EXPECT_EQ(probe.ProbeDecodeSession(no_config), DecodeSessionKind::kUnknown);
  StreamInfo no_size = stream;
  no_size.format = VideoInfo{};
  EXPECT_EQ(probe.ProbeDecodeSession(no_size), DecodeSessionKind::kUnknown);
  StreamInfo audio;
  audio.codec = CodecId::kAac;
  audio.format = AudioInfo{.sample_rate = 48000, .channel_count = 2};
  EXPECT_EQ(probe.ProbeDecodeSession(audio), DecodeSessionKind::kUnknown);
  StreamInfo unsupported = stream;
  unsupported.codec = CodecId::kTheora;
  EXPECT_EQ(probe.ProbeDecodeSession(unsupported), DecodeSessionKind::kUnknown);
}

TEST(SystemPlatformProbeTest, ProviderAnswersFromTheSystemProbe) {
  const AppleCapabilityProvider provider(MakeSystemPlatformProbe());
  CapabilityRequest request;
  request.stream = StreamFor(CodecId::kH264, "h264_high_bframes.mp4", "avcC", 320, 240);
  const auto answer = provider.QueryDecoding(request);
  ASSERT_TRUE(answer.ok());
  EXPECT_TRUE(answer->supported);
}

struct VideoCase {
  const char* name;
  CodecId codec;
  CMVideoCodecType platform_codec;
  const char* codec_string;
  bool supports_software;
};

constexpr std::array kVideoCases{
    VideoCase{.name = "H264",
              .codec = CodecId::kH264,
              .platform_codec = kCMVideoCodecType_H264,
              .codec_string = "avc1.64001f",
              .supports_software = true},
    VideoCase{.name = "Hevc",
              .codec = CodecId::kHevc,
              .platform_codec = kCMVideoCodecType_HEVC,
              .codec_string = "hvc1.1.6.L93.B0",
              .supports_software = true},
    VideoCase{.name = "Vp9",
              .codec = CodecId::kVp9,
              .platform_codec = kCMVideoCodecType_VP9,
              .codec_string = "vp09.00.10.08",
              .supports_software = false},
    VideoCase{.name = "Av1",
              .codec = CodecId::kAv1,
              .platform_codec = kCMVideoCodecType_AV1,
              .codec_string = "av01.0.04M.08",
              .supports_software = false},
};

class SystemVideoCapabilityTest : public testing::TestWithParam<VideoCase> {};

void ExpectPqSupport(const AppleCapabilityProvider& provider, CapabilityRequest request,
                     bool sdr_supported) {
  request.hdr_format = "pq";
  const bool hdr_supported =
      sdr_supported && request.stream.codec != CodecId::kH264 && AVPlayer.eligibleForHDRPlayback;
  const auto answer = provider.QueryDecoding(request);
  ASSERT_TRUE(answer.ok()) << answer.status();
  EXPECT_EQ(answer->supported, hdr_supported);
}

TEST_P(SystemVideoCapabilityTest, MatchesPlatform) {
  const VideoCase& row = GetParam();
  const AppleCapabilityProvider provider(MakeSystemPlatformProbe());
  CapabilityRequest request;
  request.stream.codec = row.codec;
  request.stream.codec_string = row.codec_string;
  VideoInfo video;
  video.coded_width = 1280;
  video.coded_height = 720;
  request.stream.format = video;
  const bool hardware = VTIsHardwareDecodeSupported(row.platform_codec) != 0;
  const bool supported = hardware || row.supports_software;
  const auto answer = provider.QueryDecoding(request);
  ASSERT_TRUE(answer.ok()) << answer.status();
  EXPECT_EQ(answer->supported, supported);
  EXPECT_EQ(answer->smooth, supported);
  EXPECT_EQ(answer->power_efficient, hardware);
  RecordProperty("codec", row.codec_string);
  RecordProperty("codec_supported", answer->supported ? "true" : "false");
  RecordProperty("hardware_decode", answer->power_efficient ? "true" : "false");

  ExpectPqSupport(provider, request, supported);
}

INSTANTIATE_TEST_SUITE_P(VideoToolbox, SystemVideoCapabilityTest, testing::ValuesIn(kVideoCases),
                         [](const testing::TestParamInfo<VideoCase>& info) {
                           return std::string(info.param.name);
                         });

TEST(SystemPlatformProbeTest, ProviderOutputCapabilityMatchesPlatform) {
  const AppleCapabilityProvider provider(MakeSystemPlatformProbe());
  const OutputCapabilities output = provider.QueryOutput();
  EXPECT_EQ(output.hdr_eligible, static_cast<bool>(AVPlayer.eligibleForHDRPlayback));
#if TARGET_OS_IOS || TARGET_OS_TV
  EXPECT_EQ(output.maximum_output_channels,
            [AVAudioSession sharedInstance].maximumOutputNumberOfChannels);
#else
  EXPECT_EQ(output.maximum_output_channels, 0);
#endif
  RecordProperty("hdr_eligible", output.hdr_eligible ? "true" : "false");
  RecordProperty("maximum_output_channels", output.maximum_output_channels);
}

}
}
