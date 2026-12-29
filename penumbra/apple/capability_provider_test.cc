#include "penumbra/apple/capability_provider.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/encryption_info.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

class FakeProbe : public PlatformProbe {
 public:
  bool IsHardwareDecodeSupported(CodecId codec) const override {
    return hardware.contains(codec);
  }

  DecodeSessionKind ProbeDecodeSession(
      const StreamInfo& stream) const override {
    ++session_probes;
    const auto found = sessions.find(stream.codec);
    return found == sessions.end() ? DecodeSessionKind::kUnknown
                                   : found->second;
  }

  int32_t MaximumOutputChannels() const override {
    ++output_reads;
    return channels;
  }

  bool EligibleForHdrPlayback() const override { return hdr; }

  std::set<CodecId> hardware = {CodecId::kH264, CodecId::kHevc, CodecId::kVp9,
                                CodecId::kAv1};
  std::map<CodecId, DecodeSessionKind> sessions;
  int32_t channels = 6;
  bool hdr = true;
  mutable int session_probes = 0;
  mutable int output_reads = 0;
};

CapabilityRequest Video(CodecId codec, std::string codec_string,
                        int32_t width = 1920, int32_t height = 1080,
                        int64_t frames_per_second = 30) {
  CapabilityRequest request;
  request.stream.codec = codec;
  request.stream.codec_string = std::move(codec_string);
  VideoInfo video;
  video.coded_width = width;
  video.coded_height = height;
  video.display_width = width;
  video.display_height = height;
  const std::optional<Rational> rate = Rational::Create(frames_per_second, 1);
  if (rate.has_value()) {
    video.frame_rate = *rate;
  }
  request.stream.format = video;
  request.mime_type = "video/mp4";
  return request;
}

CapabilityRequest Audio(CodecId codec, std::string codec_string,
                        int32_t channels = 2) {
  CapabilityRequest request;
  request.stream.codec = codec;
  request.stream.codec_string = std::move(codec_string);
  request.stream.format =
      AudioInfo{.sample_rate = 48000, .channel_count = channels};
  request.mime_type = "audio/mp4";
  return request;
}

DecodingCapability Query(const AppleCapabilityProvider& provider,
                         const CapabilityRequest& request) {
  const auto result = provider.QueryDecoding(request);
  EXPECT_TRUE(result.ok()) << result.status();
  return result.ok() ? *result : DecodingCapability{};
}

TEST(AppleCapabilityProviderTest,
     HardwareSessionIsSupportedSmoothAndEfficient) {
  auto probe = std::make_shared<FakeProbe>();
  probe->sessions[CodecId::kH264] = DecodeSessionKind::kHardware;
  const AppleCapabilityProvider provider(probe);
  const DecodingCapability capability =
      Query(provider, Video(CodecId::kH264, "avc1.640033", 3840, 2160, 60));
  EXPECT_TRUE(capability.supported);
  EXPECT_TRUE(capability.smooth);
  EXPECT_TRUE(capability.power_efficient);
  EXPECT_EQ(capability.preferred_output_mode, OutputMode::kTexture);
  EXPECT_FALSE(capability.accepts_fragments);
}

TEST(AppleCapabilityProviderTest, SoftwareSessionIsSupportedButNotEfficient) {
  auto probe = std::make_shared<FakeProbe>();
  probe->sessions[CodecId::kH264] = DecodeSessionKind::kSoftware;
  const AppleCapabilityProvider provider(probe);
  const DecodingCapability small =
      Query(provider, Video(CodecId::kH264, "avc1.7a001f", 1280, 720, 30));
  EXPECT_TRUE(small.supported);
  EXPECT_TRUE(small.smooth);
  EXPECT_FALSE(small.power_efficient);
  const DecodingCapability large =
      Query(provider, Video(CodecId::kH264, "avc1.7a0033", 3840, 2160, 60));
  EXPECT_TRUE(large.supported);
  EXPECT_FALSE(large.smooth);
}

TEST(AppleCapabilityProviderTest, FailedSessionIsUnsupported) {
  auto probe = std::make_shared<FakeProbe>();
  probe->sessions[CodecId::kHevc] = DecodeSessionKind::kNone;
  const AppleCapabilityProvider provider(probe);
  EXPECT_FALSE(
      Query(provider, Video(CodecId::kHevc, "hvc1.1.6.L93.B0")).supported);
}

TEST(AppleCapabilityProviderTest,
     SoftwareSessionDoesNotSatisfyHardwareOnlyCodecs) {
  auto probe = std::make_shared<FakeProbe>();
  probe->sessions[CodecId::kAv1] = DecodeSessionKind::kSoftware;
  probe->sessions[CodecId::kVp9] = DecodeSessionKind::kSoftware;
  const AppleCapabilityProvider provider(probe);
  EXPECT_FALSE(
      Query(provider, Video(CodecId::kAv1, "av01.0.04M.08")).supported);
  EXPECT_FALSE(
      Query(provider, Video(CodecId::kVp9, "vp09.00.10.08")).supported);
}

bool Supports(const AppleCapabilityProvider& provider, CodecId codec,
              const std::string& codec_string) {
  return Query(provider, Video(codec, codec_string)).supported;
}

TEST(AppleCapabilityProviderTest, LimitTableAcceptsH264ProfilesAndLevels) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_TRUE(Supports(provider, CodecId::kH264, "avc1.64001f"));
  EXPECT_TRUE(Supports(provider, CodecId::kH264, "avc1.4d0028"));
  EXPECT_FALSE(Supports(provider, CodecId::kH264, "avc1.58001f"));
  EXPECT_FALSE(Supports(provider, CodecId::kH264, "avc1.64003f"));
}

TEST(AppleCapabilityProviderTest, LimitTableAcceptsHevcProfilesAndLevels) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_TRUE(Supports(provider, CodecId::kHevc, "hvc1.1.6.L153.B0"));
  EXPECT_TRUE(Supports(provider, CodecId::kHevc, "hev1.A2.4.L120.B0"));
  EXPECT_FALSE(Supports(provider, CodecId::kHevc, "hvc1.3.6.L93.B0"));
  EXPECT_FALSE(Supports(provider, CodecId::kHevc, "hvc1.1.6.L255.B0"));
}

TEST(AppleCapabilityProviderTest, LimitTableAcceptsVp9AndAv1Profiles) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_TRUE(Supports(provider, CodecId::kVp9, "vp09.02.10.10"));
  EXPECT_FALSE(Supports(provider, CodecId::kVp9, "vp09.01.10.08"));
  EXPECT_TRUE(Supports(provider, CodecId::kAv1, "av01.0.08M.10"));
  EXPECT_FALSE(Supports(provider, CodecId::kAv1, "av01.1.08M.08"));
  EXPECT_FALSE(Supports(provider, CodecId::kAv1, "av01.0.31M.08"));
}

TEST(AppleCapabilityProviderTest, VideoWithoutHardwareOnlyDecodesH264AndHevc) {
  auto probe = std::make_shared<FakeProbe>();
  probe->hardware.clear();
  const AppleCapabilityProvider provider(probe);
  EXPECT_TRUE(Query(provider, Video(CodecId::kH264, "avc1.64001f")).supported);
  EXPECT_FALSE(
      Query(provider, Video(CodecId::kH264, "avc1.64001f")).power_efficient);
  EXPECT_TRUE(
      Query(provider, Video(CodecId::kHevc, "hvc1.1.6.L93.B0")).supported);
  EXPECT_FALSE(
      Query(provider, Video(CodecId::kVp9, "vp09.00.10.08")).supported);
  EXPECT_FALSE(
      Query(provider, Video(CodecId::kAv1, "av01.0.04M.08")).supported);
}

TEST(AppleCapabilityProviderTest, CodecIdAloneIsEnough) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_TRUE(Query(provider, Video(CodecId::kH264, "")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kUnknown, "")).supported);
}

TEST(AppleCapabilityProviderTest,
     MalformedOrMismatchedCodecStringsAreUnsupported) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_FALSE(Query(provider, Video(CodecId::kH264, "avc1.zz")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kH264, "avc1.64001")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kH264, "vp8")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kHevc, "avc1.64001f")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kHevc, "hvc1.1.6")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kAv1, "av01.0")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kVp9, "vp09.00")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kVp8, "vp8")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kTheora, "theora")).supported);
}

TEST(AppleCapabilityProviderTest, DolbyVisionStringsAreHevc) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_TRUE(
      Query(provider, Video(CodecId::kUnknown, "dvh1.08.06")).supported);
  EXPECT_TRUE(Query(provider, Video(CodecId::kHevc, "dvhe.05.06")).supported);
}

TEST(AppleCapabilityProviderTest, AudioCodecsAreSupportedWithAnyChannelCount) {
  auto probe = std::make_shared<FakeProbe>();
  probe->channels = 2;
  const AppleCapabilityProvider provider(probe);
  for (const CodecId codec :
       {CodecId::kAac, CodecId::kMp3, CodecId::kAc3, CodecId::kEac3,
        CodecId::kFlac, CodecId::kOpus, CodecId::kPcm, CodecId::kAlac}) {
    const DecodingCapability capability = Query(provider, Audio(codec, "", 8));
    EXPECT_TRUE(capability.supported) << static_cast<int>(codec);
    EXPECT_TRUE(capability.smooth);
    EXPECT_TRUE(capability.power_efficient);
  }
}

TEST(AppleCapabilityProviderTest,
     MismatchedStreamTypesAndUnknownAudioAreUnsupported) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_FALSE(Query(provider, Audio(CodecId::kVorbis, "vorbis")).supported);
  EXPECT_FALSE(Query(provider, Audio(CodecId::kH264, "avc1.64001f")).supported);
  EXPECT_FALSE(Query(provider, Video(CodecId::kAac, "mp4a.40.2")).supported);
}

CapabilityRequest HdrRequest(CodecId codec, std::string codec_string,
                             std::string hdr_format) {
  CapabilityRequest request = Video(codec, std::move(codec_string));
  request.hdr_format = std::move(hdr_format);
  return request;
}

TEST(AppleCapabilityProviderTest, EveryHdrFormatIsSupportedOnHevcWhenEligible) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  for (const char* format :
       {"pq", "smpteSt2084", "hdr10", "hlg", "arib-std-b67", "dolby-vision"}) {
    EXPECT_TRUE(
        Query(provider, HdrRequest(CodecId::kHevc, "hvc1.2.4.L153.B0", format))
            .supported)
        << format;
  }
}

TEST(AppleCapabilityProviderTest, HdrCodecsAreLimited) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_TRUE(Query(provider, HdrRequest(CodecId::kAv1, "av01.0.08M.10", "pq"))
                  .supported);
  EXPECT_FALSE(Query(provider,
                     HdrRequest(CodecId::kAv1, "av01.0.08M.10", "dolby-vision"))
                   .supported);
  EXPECT_FALSE(Query(provider, HdrRequest(CodecId::kH264, "avc1.640033", "pq"))
                   .supported);
  EXPECT_FALSE(Query(provider, HdrRequest(CodecId::kHevc, "hvc1.2.4.L153.B0",
                                          "unknown-format"))
                   .supported);
}

TEST(AppleCapabilityProviderTest, HdrNeedsAnEligibleDisplay) {
  auto probe = std::make_shared<FakeProbe>();
  probe->hdr = false;
  const AppleCapabilityProvider provider(probe);
  CapabilityRequest request =
      HdrRequest(CodecId::kHevc, "hvc1.2.4.L153.B0", "pq");
  EXPECT_FALSE(Query(provider, request).supported);
  request.hdr_format.clear();
  EXPECT_TRUE(Query(provider, request).supported);
}

TEST(AppleCapabilityProviderTest, HdrOnAudioIsUnsupported) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  CapabilityRequest request = Audio(CodecId::kAac, "mp4a.40.2");
  request.hdr_format = "pq";
  EXPECT_FALSE(Query(provider, request).supported);
}

TEST(AppleCapabilityProviderTest,
     KeySystemsEncryptionContainersAndTextAreUnsupported) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  CapabilityRequest request = Video(CodecId::kH264, "avc1.64001f");
  request.key_system = "com.apple.fps";
  EXPECT_FALSE(Query(provider, request).supported);
  request.key_system.clear();
  request.encryption_scheme = EncryptionScheme::kCenc;
  EXPECT_FALSE(Query(provider, request).supported);
  CapabilityRequest text;
  text.stream.format = TextInfo{};
  EXPECT_FALSE(Query(provider, text).supported);
}

TEST(AppleCapabilityProviderTest, MimeTypeMustNameAReadableContainer) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  CapabilityRequest request = Video(CodecId::kH264, "avc1.64001f");
  request.mime_type = "video/x-unknown";
  EXPECT_FALSE(Query(provider, request).supported);
  request.mime_type = "Video/MP4; codecs=\"avc1.64001f\"";
  EXPECT_TRUE(Query(provider, request).supported);
  request.mime_type.clear();
  EXPECT_TRUE(Query(provider, request).supported);
}

TEST(AppleCapabilityProviderTest, InvalidRequestsAreRejected) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  CapabilityRequest request = Video(CodecId::kH264, "");
  request.bitrate = -1;
  EXPECT_EQ(provider.QueryDecoding(request).status().code(),
            absl::StatusCode::kInvalidArgument);
  request = Video(CodecId::kH264, "", -1, 1080);
  EXPECT_EQ(provider.QueryDecoding(request).status().code(),
            absl::StatusCode::kInvalidArgument);
}

TEST(AppleCapabilityProviderTest, AnswersAreCachedUntilInvalidated) {
  auto probe = std::make_shared<FakeProbe>();
  probe->sessions[CodecId::kH264] = DecodeSessionKind::kHardware;
  AppleCapabilityProvider provider(probe);
  const CapabilityRequest request = Video(CodecId::kH264, "avc1.64001f");
  EXPECT_TRUE(Query(provider, request).supported);
  EXPECT_TRUE(Query(provider, request).supported);
  EXPECT_EQ(probe->session_probes, 1);
  probe->sessions[CodecId::kH264] = DecodeSessionKind::kNone;
  EXPECT_TRUE(Query(provider, request).supported);
  provider.Invalidate();
  EXPECT_FALSE(Query(provider, request).supported);
  EXPECT_EQ(probe->session_probes, 2);
}

class InvalidatingProbe final : public FakeProbe {
 public:
  DecodeSessionKind ProbeDecodeSession(
      const StreamInfo& stream) const override {
    const DecodeSessionKind kind = FakeProbe::ProbeDecodeSession(stream);
    if (on_probe) {
      std::exchange(on_probe, {})();
    }
    return kind;
  }

  mutable std::function<void()> on_probe;
};

TEST(AppleCapabilityProviderTest,
     AChangeDuringAProbeNeitherBlocksNorLeavesItsAnswerCached) {
  auto probe = std::make_shared<InvalidatingProbe>();
  AppleCapabilityProvider provider(probe);
  probe->on_probe = [&provider] { provider.Invalidate(); };
  const CapabilityRequest request = Video(CodecId::kH264, "avc1.640028");
  EXPECT_TRUE(Query(provider, request).supported);
  EXPECT_TRUE(Query(provider, request).supported);
  EXPECT_TRUE(Query(provider, request).supported);
  EXPECT_EQ(probe->session_probes, 2);
}

TEST(AppleCapabilityProviderTest, OutputCapabilitiesAreCachedUntilInvalidated) {
  auto probe = std::make_shared<FakeProbe>();
  AppleCapabilityProvider provider(probe);
  EXPECT_EQ(
      provider.QueryOutput(),
      (OutputCapabilities{.maximum_output_channels = 6, .hdr_eligible = true}));
  probe->channels = 2;
  probe->hdr = false;
  EXPECT_EQ(provider.QueryOutput().maximum_output_channels, 6);
  EXPECT_EQ(probe->output_reads, 1);
  provider.Invalidate();
  EXPECT_EQ(provider.QueryOutput(),
            (OutputCapabilities{.maximum_output_channels = 2,
                                .hdr_eligible = false}));
}

TEST(AppleCapabilityProviderTest, CacheStaysBoundedUnderManyDistinctQueries) {
  auto probe = std::make_shared<FakeProbe>();
  const AppleCapabilityProvider provider(probe);
  for (int64_t bitrate = 0; bitrate < 1200; ++bitrate) {
    CapabilityRequest request = Video(CodecId::kH264, "avc1.64001f");
    request.bitrate = bitrate;
    EXPECT_TRUE(Query(provider, request).supported);
  }
  EXPECT_EQ(probe->session_probes, 1200);
}

StreamConfig NalConfig(CodecId codec, uint32_t track) {
  StreamConfig config;
  config.info = Video(codec, "").stream;
  config.info.track_id = track;
  return config;
}

TEST(AppleCapabilityProviderTest,
     ConfigChangeIsAllowedForNalVideoOnTheSameTrack) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  for (const CodecId codec : {CodecId::kH264, CodecId::kHevc}) {
    const auto result =
        provider.CanChangeType(NalConfig(codec, 1), NalConfig(codec, 1));
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(*result);
  }
  EXPECT_FALSE(*provider.CanChangeType(NalConfig(CodecId::kH264, 1),
                                       NalConfig(CodecId::kH264, 2)));
  EXPECT_FALSE(*provider.CanChangeType(NalConfig(CodecId::kH264, 1),
                                       NalConfig(CodecId::kHevc, 1)));
  EXPECT_FALSE(*provider.CanChangeType(NalConfig(CodecId::kAv1, 1),
                                       NalConfig(CodecId::kAv1, 1)));
}

TEST(AppleCapabilityProviderTest,
     ConfigChangeIsDeniedForOutputAndEncryptionChanges) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  StreamConfig punch_out = NalConfig(CodecId::kH264, 1);
  punch_out.output_mode = OutputMode::kPunchOut;
  EXPECT_FALSE(
      *provider.CanChangeType(NalConfig(CodecId::kH264, 1), punch_out));
  StreamConfig encrypted = NalConfig(CodecId::kH264, 1);
  encrypted.encryption_scheme = EncryptionScheme::kCenc;
  EXPECT_FALSE(
      *provider.CanChangeType(NalConfig(CodecId::kH264, 1), encrypted));
}

TEST(AppleCapabilityProviderTest,
     ConfigChangeIsDeniedWhenTheTargetCannotDecode) {
  auto probe = std::make_shared<FakeProbe>();
  probe->sessions[CodecId::kH264] = DecodeSessionKind::kNone;
  const AppleCapabilityProvider provider(probe);
  EXPECT_FALSE(*provider.CanChangeType(NalConfig(CodecId::kH264, 1),
                                       NalConfig(CodecId::kH264, 1)));
}

StreamConfig AacConfig(uint8_t config_byte) {
  StreamConfig config;
  config.info = Audio(CodecId::kAac, "mp4a.40.2").stream;
  config.info.track_id = 2;
  config.info.aac_framing = AacFraming::kRaw;
  const std::array<uint8_t, 2> bytes = {config_byte, 0x08};
  config.info.codec_config = SharedBytes::Copy(bytes);
  return config;
}

TEST(AppleCapabilityProviderTest, AacConfigChangeNeedsIdenticalConfig) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>());
  EXPECT_TRUE(*provider.CanChangeType(AacConfig(0x12), AacConfig(0x12)));
  EXPECT_FALSE(*provider.CanChangeType(AacConfig(0x12), AacConfig(0x13)));
}

TEST(AppleCapabilityProviderTest,
     ABundledDecoderSupportsAv1WithoutHardwareButNotEfficiently) {
  auto probe = std::make_shared<FakeProbe>();
  probe->hardware.erase(CodecId::kAv1);
  probe->hardware.erase(CodecId::kVp9);
  const AppleCapabilityProvider provider(probe, {CodecId::kAv1});
  const DecodingCapability small =
      Query(provider, Video(CodecId::kAv1, "av01.0.08M.08", 1920, 1080, 30));
  EXPECT_TRUE(small.supported);
  EXPECT_TRUE(small.smooth);
  EXPECT_FALSE(small.power_efficient);
  const DecodingCapability large =
      Query(provider, Video(CodecId::kAv1, "av01.0.13M.10", 3840, 2160, 60));
  EXPECT_TRUE(large.supported);
  EXPECT_FALSE(large.smooth);
  EXPECT_FALSE(
      Query(provider, Video(CodecId::kAv1, "av01.1.08M.08")).supported);
  EXPECT_FALSE(
      Query(provider, Video(CodecId::kVp9, "vp09.00.10.08")).supported);
}

TEST(AppleCapabilityProviderTest, ABundledDecoderCoversAFailedSystemSession) {
  auto probe = std::make_shared<FakeProbe>();
  probe->sessions[CodecId::kAv1] = DecodeSessionKind::kNone;
  const AppleCapabilityProvider provider(probe, {CodecId::kAv1});
  const DecodingCapability capability =
      Query(provider, Video(CodecId::kAv1, "av01.0.08M.08"));
  EXPECT_TRUE(capability.supported);
  EXPECT_FALSE(capability.power_efficient);
}

TEST(AppleCapabilityProviderTest, HardwareStaysEfficientBesideABundledDecoder) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>(),
                                         {CodecId::kAv1});
  const DecodingCapability capability =
      Query(provider, Video(CodecId::kAv1, "av01.0.13M.10", 3840, 2160, 60));
  EXPECT_TRUE(capability.supported);
  EXPECT_TRUE(capability.smooth);
  EXPECT_TRUE(capability.power_efficient);
}

TEST(AppleCapabilityProviderTest, TheSystemDecodesWhatItCanUnlessToldNotTo) {
  const AppleCapabilityProvider provider(std::make_shared<FakeProbe>(),
                                         {CodecId::kAv1});
  const StreamInfo av1 = Video(CodecId::kAv1, "av01.0.08M.08").stream;
  const StreamInfo h264 = Video(CodecId::kH264, "avc1.64001f").stream;
  EXPECT_EQ(provider.SelectVideoPath(av1, HardwarePreference::kAuto),
            VideoDecodePath::kSystem);
  EXPECT_EQ(provider.SelectVideoPath(av1, HardwarePreference::kAlways),
            VideoDecodePath::kSystem);
  EXPECT_EQ(provider.SelectVideoPath(av1, HardwarePreference::kNever),
            VideoDecodePath::kSoftware);
  EXPECT_EQ(provider.SelectVideoPath(h264, HardwarePreference::kNever),
            VideoDecodePath::kSystem);
}

TEST(AppleCapabilityProviderTest, TheBundledDecoderTakesWhatTheSystemCannot) {
  auto probe = std::make_shared<FakeProbe>();
  probe->hardware.erase(CodecId::kAv1);
  probe->hardware.erase(CodecId::kVp9);
  const AppleCapabilityProvider bundled(probe, {CodecId::kAv1});
  const AppleCapabilityProvider plain(probe);
  const StreamInfo av1 = Video(CodecId::kAv1, "av01.0.08M.08").stream;
  EXPECT_EQ(bundled.SelectVideoPath(av1, HardwarePreference::kAuto),
            VideoDecodePath::kSoftware);
  EXPECT_EQ(bundled.SelectVideoPath(av1, HardwarePreference::kAlways),
            VideoDecodePath::kSoftware);
  EXPECT_EQ(plain.SelectVideoPath(av1, HardwarePreference::kAuto),
            VideoDecodePath::kNone);
  EXPECT_EQ(plain.SelectVideoPath(av1, HardwarePreference::kNever),
            VideoDecodePath::kNone);
  EXPECT_EQ(
      bundled.SelectVideoPath(Video(CodecId::kVp9, "vp09.00.10.08").stream,
                              HardwarePreference::kAuto),
      VideoDecodePath::kNone);
  EXPECT_EQ(
      bundled.SelectVideoPath(Video(CodecId::kAv1, "av01.1.08M.08").stream,
                              HardwarePreference::kNever),
      VideoDecodePath::kNone);
  EXPECT_EQ(
      bundled.SelectVideoPath(Video(CodecId::kH264, "av01.0.08M.08").stream,
                              HardwarePreference::kAuto),
      VideoDecodePath::kNone);
  StreamInfo bare;
  bare.codec = CodecId::kAv1;
  bare.format = VideoInfo{};
  EXPECT_EQ(bundled.SelectVideoPath(bare, HardwarePreference::kAuto),
            VideoDecodePath::kSoftware);
  probe->sessions[CodecId::kAv1] = DecodeSessionKind::kHardware;
  EXPECT_EQ(bundled.SelectVideoPath(av1, HardwarePreference::kAuto),
            VideoDecodePath::kSystem);
}

}
}
