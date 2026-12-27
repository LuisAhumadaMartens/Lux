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
    {"H264High", "h264_high_bframes.mp4", StreamType::kVideo, "video/mp4",
     "avc1.64000A", true},
    {"H264Baseline", "h264_baseline.h264", StreamType::kVideo, "",
     "avc1.42C00A", true},
    {"HevcMain", "hevc_main_bframes.mp4", StreamType::kVideo, "video/mp4",
     "hvc1.1.6.L30.90", true},
    {"HevcMain10", "hevc_main10_bframes.mp4", StreamType::kVideo, "video/mp4",
     "hvc1.2.4.L30.90", true},
    {"Vp8", "vp8_vorbis.webm", StreamType::kVideo, "video/webm", "vp8", false},
    {"Vp9Profile0", "vp9_profile0.webm", StreamType::kVideo, "video/webm",
     "vp09.00.10.08", false},
    {"Vp9Profile2", "vp9_profile2.webm", StreamType::kVideo, "video/webm",
     "vp09.02.10.10", false},
    {"Av1Main", "av1_main.mp4", StreamType::kVideo, "video/mp4",
     "av01.0.00M.08", false},
    {"Av1Main10", "av1_main10.mp4", StreamType::kVideo, "video/mp4",
     "av01.0.00M.10", false},
    {"AacLc", "aac_lc.m4a", StreamType::kAudio, "audio/mp4", "mp4a.40.2", true},
    {"Opus", "opus.ogg", StreamType::kAudio, "audio/ogg", "opus", false},
    {"Vorbis", "vp8_vorbis.webm", StreamType::kAudio, "video/webm", "vorbis",
     false},
    {"Mp3", "mp3.mp3", StreamType::kAudio, "audio/mpeg", "mp3", false},
    {"Ac3", "ac3.ac3", StreamType::kAudio, "", "ac-3", true},
    {"Eac3", "eac3.eac3", StreamType::kAudio, "", "ec-3", true},
    {"Flac", "flac.flac", StreamType::kAudio, "audio/flac", "flac", false},
});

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
  ASSERT_FALSE(clip->samples.empty());
  clip->info.codec_string = fixture.codec;
  CapabilityRequest query;
  query.stream = clip->info;
  query.mime_type = fixture.mime;
  const DesktopCapabilityProvider provider(
      DecodeLimits{}, std::make_shared<SoftwareDecoderProbe>());
  const auto capability = provider.QueryDecoding(query);
  ASSERT_TRUE(capability.ok()) << capability.status();
  ASSERT_TRUE(capability->supported);

  DesktopComponentFactory factory;
  auto available = factory.GetDecoderCandidates(fixture.type);
  ASSERT_TRUE(available.ok()) << available.status();
  SelectionRequest selection;
  selection.stream.info = clip->info;
  selection.stream.output_mode = capability->preferred_output_mode;
  const auto candidates =
      SelectDecoderCandidates(std::move(*available), selection);
  ASSERT_FALSE(candidates.empty());
  ASSERT_EQ(candidates.front().kind, DecoderKind::kBundledSoftware);

  const auto events = std::make_shared<decode_test::EventCollector>();
  constexpr SeekTicket kTicket = 1;
  auto decoder = factory.CreateDecoder(candidates.front(), selection.stream,
                                       kTicket, events);
  ASSERT_TRUE(decoder.ok()) << decoder.status();
  const auto output = decode_test::RunDecode({.decoder = decoder->get(),
                                              .events = events.get(),
                                              .ticket = kTicket,
                                              .samples = clip->samples,
                                              .end_stream = true,
                                              .stop_after_writes = 0});
  const auto stopped = (*decoder)->Stop();
  EXPECT_TRUE(stopped.ok()) << stopped;
  EXPECT_FALSE(output.timed_out);
  ASSERT_TRUE(output.errors.empty()) << output.errors.front().status;
  EXPECT_TRUE(output.end_of_stream);
  if (fixture.type == StreamType::kVideo) {
    EXPECT_FALSE(output.video.empty());
  } else {
    EXPECT_TRUE(std::ranges::any_of(output.audio, [](const auto& buffer) {
      return buffer.frame_count > 0;
    }));
  }
}

INSTANTIATE_TEST_SUITE_P(Clips, DesktopDecodeCapabilityTest,
                         ::testing::ValuesIn(kFixtures), [](const auto& info) {
                           return std::string(info.param.name);
                         });

}
}
