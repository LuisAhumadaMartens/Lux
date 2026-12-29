#include "umbra/manifest/hls_low_latency.h"

#include <cstddef>
#include <string>
#include <string_view>

#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/presentation.h"

namespace umbra::manifest {
namespace {

std::string Playlist(std::string_view target_duration,
                     std::string_view server_control, std::string_view part_inf,
                     bool program_date_time) {
  std::string text = "#EXTM3U\n#EXT-X-VERSION:9\n#EXT-X-TARGETDURATION:";
  text.append(target_duration);
  text.append("\n#EXT-X-MEDIA-SEQUENCE:10\n");
  text.append(server_control);
  text.append(part_inf);
  if (program_date_time) {
    text.append("#EXT-X-PROGRAM-DATE-TIME:2026-01-01T00:00:00.000Z\n");
  }
  text.append("#EXTINF:4,\nsegment10.m4s\n#EXTINF:4,\nsegment11.m4s\n");
  text.append("#EXT-X-PART:DURATION=0.5,URI=\"segment12.0.m4s\"\n");
  return text;
}

Presentation Parse(const std::string& text) {
  const auto parsed = ParseHlsPlaylist(text);
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  return parsed.ok() ? *parsed : Presentation{};
}

constexpr std::string_view kPartInf = "#EXT-X-PART-INF:PART-TARGET=0.5\n";
constexpr std::string_view kBlocking =
    "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=YES,PART-HOLD-BACK=1.5\n";

TEST(HlsLowLatencyTest, ARegularLivePlaylistIsNotLowLatencyAndHasNoReason) {
  const Presentation presentation =
      Parse(Playlist("4", "#EXT-X-SERVER-CONTROL:HOLD-BACK=12\n", "", true));
  EXPECT_EQ(DecideHlsLowLatency(presentation, {}),
            (HlsLowLatencyDecision{.low_latency = false, .reason = ""}));
}

TEST(HlsLowLatencyTest, AVodPlaylistIsNeverLowLatency) {
  Presentation presentation = Parse(Playlist("4", kBlocking, kPartInf, true));
  presentation.type = PresentationType::kStatic;
  EXPECT_EQ(DecideHlsLowLatency(presentation, {}),
            (HlsLowLatencyDecision{.low_latency = false, .reason = ""}));
}

TEST(HlsLowLatencyTest, AProfileServerPlaysAtLowLatency) {
  const Presentation presentation =
      Parse(Playlist("4", kBlocking, kPartInf, true));
  EXPECT_EQ(DecideHlsLowLatency(presentation, {}),
            (HlsLowLatencyDecision{.low_latency = true, .reason = ""}));
}

TEST(HlsLowLatencyTest, AnHttp1ServerPlaysAtRegularLatencyWithAReason) {
  Presentation presentation = Parse(Playlist("4", kBlocking, kPartInf, true));
  ASSERT_TRUE(presentation.hls.has_value());
  for (const penumbra::HttpProtocol protocol :
       {penumbra::HttpProtocol::kHttp1_0, penumbra::HttpProtocol::kHttp1_1}) {
    presentation.hls->playlist_protocol = protocol;
    const HlsLowLatencyDecision decision =
        DecideHlsLowLatency(presentation, {});
    EXPECT_FALSE(decision.low_latency);
    EXPECT_EQ(decision.reason,
              "the server profile needs HTTP/2 or HTTP/3 to play within two "
              "target durations of the live edge");
  }
}

TEST(HlsLowLatencyTest, AMultiplexedOrUnreportedTransportPassesTheProfile) {
  Presentation presentation = Parse(Playlist("4", kBlocking, kPartInf, true));
  ASSERT_TRUE(presentation.hls.has_value());
  for (const penumbra::HttpProtocol protocol :
       {penumbra::HttpProtocol::kUnknown, penumbra::HttpProtocol::kHttp2,
        penumbra::HttpProtocol::kHttp3}) {
    presentation.hls->playlist_protocol = protocol;
    EXPECT_EQ(DecideHlsLowLatency(presentation, {}),
              (HlsLowLatencyDecision{.low_latency = true, .reason = ""}));
  }
}

TEST(HlsLowLatencyTest, AnHttp1ServerMayStillPlayTwoTargetDurationsBack) {
  Presentation presentation = Parse(Playlist(
      "1", "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=YES,PART-HOLD-BACK=2.0\n",
      kPartInf, true));
  ASSERT_TRUE(presentation.hls.has_value());
  presentation.hls->playlist_protocol = penumbra::HttpProtocol::kHttp1_1;
  EXPECT_EQ(DecideHlsLowLatency(presentation, {}),
            (HlsLowLatencyDecision{.low_latency = true, .reason = ""}));
}

TEST(HlsLowLatencyTest, SampleAesPlaysAtLowLatency) {
  for (const std::string method : {"SAMPLE-AES", "SAMPLE-AES-CTR"}) {
    std::string text = Playlist("4", kBlocking, kPartInf, true);
    const std::size_t first_segment = text.find("#EXTINF");
    ASSERT_NE(first_segment, std::string::npos);
    text.insert(first_segment, "#EXT-X-KEY:METHOD=" + method +
                                   ",URI=\"https://cdn.test/key.bin\"\n");
    EXPECT_EQ(DecideHlsLowLatency(Parse(text), {}),
              (HlsLowLatencyDecision{.low_latency = true, .reason = ""}))
        << method;
  }
}

TEST(HlsLowLatencyTest, DisablingTheSettingPlaysAtRegularLatencyWithAReason) {
  const Presentation presentation =
      Parse(Playlist("4", kBlocking, kPartInf, true));
  EXPECT_EQ(DecideHlsLowLatency(presentation,
                                {.live_enabled = true, .hls_enabled = false}),
            (HlsLowLatencyDecision{.low_latency = false,
                                   .reason = "hls.ll.enabled is false"}));
}

TEST(HlsLowLatencyTest, DisablingLiveLowLatencyNamesThatSetting) {
  const Presentation presentation =
      Parse(Playlist("4", kBlocking, kPartInf, true));
  for (const bool hls_enabled : {true, false}) {
    SCOPED_TRACE(hls_enabled);
    EXPECT_EQ(
        DecideHlsLowLatency(
            presentation, {.live_enabled = false, .hls_enabled = hls_enabled}),
        (HlsLowLatencyDecision{.low_latency = false,
                               .reason = "live.low_latency.enabled is false"}));
  }
}

TEST(HlsLowLatencyTest, MissingProgramDateTimeFailsTheProfileCloseToTheEdge) {
  const Presentation presentation =
      Parse(Playlist("4", kBlocking, kPartInf, false));
  const HlsLowLatencyDecision decision = DecideHlsLowLatency(presentation, {});
  EXPECT_FALSE(decision.low_latency);
  EXPECT_NE(decision.reason.find("EXT-X-PROGRAM-DATE-TIME"), std::string::npos);
}

TEST(HlsLowLatencyTest, MissingBlockingReloadFailsTheProfileCloseToTheEdge) {
  const Presentation presentation = Parse(Playlist(
      "4", "#EXT-X-SERVER-CONTROL:PART-HOLD-BACK=1.5\n", kPartInf, true));
  const HlsLowLatencyDecision decision = DecideHlsLowLatency(presentation, {});
  EXPECT_FALSE(decision.low_latency);
  EXPECT_NE(decision.reason.find("CAN-BLOCK-RELOAD"), std::string::npos);
}

TEST(HlsLowLatencyTest, TwoTargetDurationsFromTheEdgeNeedsNoProfile) {
  const Presentation presentation = Parse(Playlist(
      "1", "#EXT-X-SERVER-CONTROL:PART-HOLD-BACK=2\n", kPartInf, false));
  EXPECT_EQ(DecideHlsLowLatency(presentation, {}),
            (HlsLowLatencyDecision{.low_latency = true, .reason = ""}));
}

TEST(HlsLowLatencyTest, ThePartHoldBackIsRequiredAndBoundedBelow) {
  const Presentation missing = Parse(Playlist(
      "4", "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=YES\n", kPartInf, true));
  const HlsLowLatencyDecision missing_decision =
      DecideHlsLowLatency(missing, {});
  EXPECT_FALSE(missing_decision.low_latency);
  EXPECT_NE(missing_decision.reason.find("PART-HOLD-BACK"), std::string::npos);
  const Presentation short_hold = Parse(Playlist(
      "4", "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=YES,PART-HOLD-BACK=0.75\n",
      kPartInf, true));
  const HlsLowLatencyDecision short_decision =
      DecideHlsLowLatency(short_hold, {});
  EXPECT_FALSE(short_decision.low_latency);
  EXPECT_NE(short_decision.reason.find("two PART-TARGET"), std::string::npos);
}

}
}
