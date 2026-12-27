#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "gtest/gtest.h"
#include "penumbra/desktop/capability_provider.h"
#include "penumbra/desktop/decode_test_util.h"
#include "penumbra/desktop/desktop_component_factory.h"
#include "penumbra/desktop/software_decoder_probe.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoder_types.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/reference_player/decoder_selection.h"

namespace penumbra::desktop {
namespace {

struct Fixture {
  std::string_view name;
  std::string_view file;
  StreamType type;
  std::string_view mime;
  std::string_view codec;
  bool requires_patent_decoders;
};

constexpr auto kFixtures = std::to_array<Fixture>({
    {.name = "H264High",
     .file = "h264_high_bframes.mp4",
     .type = StreamType::kVideo,
     .mime = "video/mp4",
     .codec = "avc1.64000A",
     .requires_patent_decoders = true},
    {.name = "H264Baseline",
     .file = "h264_baseline.h264",
     .type = StreamType::kVideo,
     .mime = "",
     .codec = "avc1.42C00A",
     .requires_patent_decoders = true},
    {.name = "HevcMain",
     .file = "hevc_main_bframes.mp4",
     .type = StreamType::kVideo,
     .mime = "video/mp4",
     .codec = "hvc1.1.6.L30.90",
     .requires_patent_decoders = true},
    {.name = "HevcMain10",
     .file = "hevc_main10_bframes.mp4",
     .type = StreamType::kVideo,
     .mime = "video/mp4",
     .codec = "hvc1.2.4.L30.90",
     .requires_patent_decoders = true},
    {.name = "Vp8",
     .file = "vp8_vorbis.webm",
     .type = StreamType::kVideo,
     .mime = "video/webm",
     .codec = "vp8",
     .requires_patent_decoders = false},
    {.name = "Vp9Profile0",
     .file = "vp9_profile0.webm",
     .type = StreamType::kVideo,
     .mime = "video/webm",
     .codec = "vp09.00.10.08",
     .requires_patent_decoders = false},
    {.name = "Vp9Profile2",
     .file = "vp9_profile2.webm",
     .type = StreamType::kVideo,
     .mime = "video/webm",
     .codec = "vp09.02.10.10",
     .requires_patent_decoders = false},
    {.name = "Av1Main",
     .file = "av1_main.mp4",
     .type = StreamType::kVideo,
     .mime = "video/mp4",
     .codec = "av01.0.00M.08",
     .requires_patent_decoders = false},
    {.name = "Av1Main10",
     .file = "av1_main10.mp4",
     .type = StreamType::kVideo,
     .mime = "video/mp4",
     .codec = "av01.0.00M.10",
     .requires_patent_decoders = false},
    {.name = "AacLc",
     .file = "aac_lc.m4a",
     .type = StreamType::kAudio,
     .mime = "audio/mp4",
     .codec = "mp4a.40.2",
     .requires_patent_decoders = true},
    {.name = "Opus",
     .file = "opus.ogg",
     .type = StreamType::kAudio,
     .mime = "audio/ogg",
     .codec = "opus",
     .requires_patent_decoders = false},
    {.name = "Vorbis",
     .file = "vp8_vorbis.webm",
     .type = StreamType::kAudio,
     .mime = "video/webm",
     .codec = "vorbis",
     .requires_patent_decoders = false},
    {.name = "Mp3",
     .file = "mp3.mp3",
     .type = StreamType::kAudio,
     .mime = "audio/mpeg",
     .codec = "mp3",
     .requires_patent_decoders = false},
    {.name = "Ac3",
     .file = "ac3.ac3",
     .type = StreamType::kAudio,
     .mime = "",
     .codec = "ac-3",
     .requires_patent_decoders = true},
    {.name = "Eac3",
     .file = "eac3.eac3",
     .type = StreamType::kAudio,
     .mime = "",
     .codec = "ec-3",
     .requires_patent_decoders = true},
    {.name = "Flac",
     .file = "flac.flac",
     .type = StreamType::kAudio,
     .mime = "audio/flac",
     .codec = "flac",
     .requires_patent_decoders = false},
});

void ExpectDecodedOutput(const decode_test::DecodeOutput& output,
                         StreamType type) {
  EXPECT_FALSE(output.timed_out);
  ASSERT_TRUE(output.errors.empty()) << output.errors.front().status;
  EXPECT_TRUE(output.end_of_stream);
  const bool produced =
      type == StreamType::kVideo
          ? !output.video.empty()
          : std::ranges::any_of(output.audio, [](const auto& buffer) {
              return buffer.frame_count > 0;
            });
  EXPECT_TRUE(produced);
}

void DecodeThroughEndOfStream(DesktopComponentFactory& factory,
                              const DecoderCandidate& candidate,
                              const StreamConfig& config,
                              const decode_test::ClipStream& clip) {
  const auto events = std::make_shared<decode_test::EventCollector>();
  constexpr SeekTicket kTicket = 1;
  auto decoder = factory.CreateDecoder(candidate, config, kTicket, events);
  ASSERT_TRUE(decoder.ok()) << decoder.status();
  const auto output = decode_test::RunDecode({.decoder = decoder->get(),
                                              .events = events.get(),
                                              .ticket = kTicket,
                                              .samples = clip.samples,
                                              .end_stream = true,
                                              .stop_after_writes = 0});
  const auto stopped = (*decoder)->Stop();
  EXPECT_TRUE(stopped.ok()) << stopped;
  ExpectDecodedOutput(output, config.info.type());
}

void SelectAndDecode(const decode_test::ClipStream& clip, OutputMode mode) {
  DesktopComponentFactory factory;
  auto available = factory.GetDecoderCandidates(clip.info.type());
  ASSERT_TRUE(available.ok()) << available.status();
  SelectionRequest selection;
  selection.stream.info = clip.info;
  selection.stream.output_mode = mode;
  const auto candidates =
      SelectDecoderCandidates(std::move(*available), selection);
  ASSERT_FALSE(candidates.empty());
  ASSERT_EQ(candidates.front().kind, DecoderKind::kBundledSoftware);
  DecodeThroughEndOfStream(factory, candidates.front(), selection.stream, clip);
}

void VerifyAdvertisedClip(const decode_test::ClipStream& clip,
                          std::string_view mime) {
  CapabilityRequest query;
  query.stream = clip.info;
  query.mime_type = mime;
  const DesktopCapabilityProvider provider(
      DecodeLimits{}, std::make_shared<SoftwareDecoderProbe>());
  const auto capability = provider.QueryDecoding(query);
  ASSERT_TRUE(capability.ok()) << capability.status();
  ASSERT_TRUE(capability->supported);
  SelectAndDecode(clip, capability->preferred_output_mode);
}

class DesktopDecodeCapabilityTest : public ::testing::TestWithParam<Fixture> {};

TEST_P(DesktopDecodeCapabilityTest, AdvertisedStreamDecodesThroughEndOfStream) {
  const Fixture& fixture = GetParam();
  SCOPED_TRACE(::testing::Message()
               << fixture.file << " (" << fixture.codec << ")");
  if (!LUX_FFMPEG_PATENT_DECODERS && fixture.requires_patent_decoders) {
    GTEST_SKIP() << "This fixture requires a decoder omitted by the build";
  }

  auto clip = decode_test::ReadFirstStream(fixture.file, fixture.type);
  ASSERT_TRUE(clip.ok()) << clip.status();
  clip->info.codec_string = fixture.codec;
  VerifyAdvertisedClip(*clip, fixture.mime);
}

INSTANTIATE_TEST_SUITE_P(Clips, DesktopDecodeCapabilityTest,
                         ::testing::ValuesIn(kFixtures), [](const auto& info) {
                           return std::string(info.param.name);
                         });

}
}
