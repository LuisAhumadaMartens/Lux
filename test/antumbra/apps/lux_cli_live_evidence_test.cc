#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "live_evidence.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/player/time_ranges.h"

namespace lux::cli {
namespace {

struct FakeLivePlayer {
  double time = 0.0;
  double length = std::numeric_limits<double>::infinity();
  std::vector<umbra::player::TimeRange> ranges;
  std::optional<double> latency;
  std::optional<double> target;
  bool at_edge = false;
  bool is_paused = false;

  [[nodiscard]] double current_time() const { return time; }
  [[nodiscard]] double duration() const { return length; }
  [[nodiscard]] umbra::player::TimeRanges seekable() const {
    return umbra::player::TimeRanges(ranges);
  }
  [[nodiscard]] std::optional<double> live_latency() const { return latency; }
  [[nodiscard]] std::optional<double> target_latency() const { return target; }
  [[nodiscard]] bool is_at_live_edge() const { return at_edge; }
  [[nodiscard]] bool paused() const { return is_paused; }
};

TEST(LiveEvidenceTest, OnlyAnInfiniteDurationIsLive) {
  FakeLivePlayer player;
  EXPECT_TRUE(IsLivePresentation(player));
  player.length = 30.0;
  EXPECT_FALSE(IsLivePresentation(player));
  player.length = std::numeric_limits<double>::quiet_NaN();
  EXPECT_FALSE(IsLivePresentation(player));
  player.length = -std::numeric_limits<double>::infinity();
  EXPECT_FALSE(IsLivePresentation(player));
}

TEST(LiveEvidenceTest, WritesTheLiveAttributesInMicroseconds) {
  FakeLivePlayer player;
  player.time = 1765700000.25;
  player.ranges = {{.start = 1765699970.0, .end = 1765700004.0}};
  player.latency = 3.75;
  player.target = 4.0;
  player.at_edge = true;
  EXPECT_EQ(FormatLiveEvidence(player, "seeked", 1200),
            R"({"kind":"live","trigger":"seeked","elapsed_ms":1200,)"
            R"("current_time_us":1765700000250000,)"
            R"("seekable_start_us":1765699970000000,)"
            R"("seekable_end_us":1765700004000000,)"
            R"("live_latency_us":3750000,"target_latency_us":4000000,)"
            R"("at_live_edge":true,"paused":false})");
}

TEST(LiveEvidenceTest, LeavesOutWhatThePlayerDoesNotKnow) {
  FakeLivePlayer player;
  player.is_paused = true;
  EXPECT_EQ(FormatLiveEvidence(player, "pause", 0),
            R"({"kind":"live","trigger":"pause","elapsed_ms":0,)"
            R"("current_time_us":0,"at_live_edge":false,"paused":true})");
}

TEST(LiveEvidenceTest, TheSeekableRangeSpansFromTheFirstToTheLastRange) {
  FakeLivePlayer player;
  player.ranges = {{.start = 10.0, .end = 12.0}, {.start = 14.0, .end = 20.0}};
  const std::string line = FormatLiveEvidence(player, "timeupdate", 5);
  EXPECT_NE(line.find(R"("seekable_start_us":10000000,)"), std::string::npos);
  EXPECT_NE(line.find(R"("seekable_end_us":20000000,)"), std::string::npos);
}

TEST(LiveEvidenceTest, ABehindWindowWarningCarriesItsPolicyAndPositions) {
  const umbra::base::ErrorDetail detail(
      umbra::base::ErrorCode::kLiveBehindWindow,
      umbra::base::ErrorCategory::kPlayer,
      umbra::base::ErrorSeverity::kRecoverable, false,
      {{"policy", "seek_to_live"},
       {"position_ms", "1000"},
       {"window_start_ms", "2000"},
       {"destination_ms", "33000"},
       {"url", "https://example.test/live.mpd"}},
      nullptr);
  EXPECT_EQ(FormatWarningEvidence(detail, 42000),
            R"({"kind":"warning","elapsed_ms":42000,"code":8004,)"
            R"("name":"LiveBehindWindow","policy":"seek_to_live",)"
            R"("position_ms":"1000","window_start_ms":"2000",)"
            R"("destination_ms":"33000"})");
}

TEST(LiveEvidenceTest, OtherWarningsCarryOnlyTheirCode) {
  const umbra::base::ErrorDetail detail(
      umbra::base::ErrorCode::kNetworkTimeout,
      umbra::base::ErrorCategory::kNetwork,
      umbra::base::ErrorSeverity::kRecoverable, true,
      {{"url", "https://example.test/a\"b"}, {"policy", "x"}}, nullptr);
  const std::string line = FormatWarningEvidence(detail, 7);
  EXPECT_EQ(line.find("example.test"), std::string::npos);
  EXPECT_EQ(line.find("policy"), std::string::npos);
  EXPECT_NE(line.find(R"("name":")"), std::string::npos);
}

TEST(LiveEvidenceTest, NamesTheThemeAndLayoutInUse) {
  EXPECT_EQ(FormatThemeEvidence("daylight", "two_row"),
            R"({"kind":"theme","theme":"daylight","layout":"two_row"})");
  EXPECT_EQ(FormatPaletteEvidence("display-p3"),
            R"({"kind":"palette","palette":"display-p3"})");
}

TEST(LiveEvidenceTest, EscapesText) {
  std::string line;
  AppendEvidenceText(line, "a\"b\\c\n");
  EXPECT_EQ(line, R"("a\"b\\c\u000a")");
}

}
}
