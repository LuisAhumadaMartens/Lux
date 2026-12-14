#include "penumbra/apple/system_platform_probe.h"

#import <VideoToolbox/VideoToolbox.h>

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
  const OutputCapabilities output = provider.QueryOutput();
  EXPECT_GE(output.maximum_output_channels, 0);
}

}
}
