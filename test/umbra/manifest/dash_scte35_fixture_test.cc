#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/demux/mp4_fragment.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/scte35.h"

namespace umbra::manifest {
namespace {

using ::penumbra::MediaTime;
using ::penumbra::TimeDelta;

std::string ReadFixture(std::string_view name) {
  std::ifstream file(
      std::string(LUX_MANIFEST_FIXTURE_DIR) + "/" + std::string(name),
      std::ios::binary);
  return {std::istreambuf_iterator<char>(file),
          std::istreambuf_iterator<char>()};
}

AdBreak Break(std::string id, int start_seconds, int duration_seconds) {
  AdBreak ad_break;
  ad_break.id = std::move(id);
  ad_break.start = MediaTime::FromMicroseconds(start_seconds * 1000000LL);
  ad_break.duration = TimeDelta::FromSeconds(duration_seconds);
  return ad_break;
}

std::vector<Scte35TimedSignal> SignalsFromEmsgFixture(std::string_view name) {
  const std::string box = ReadFixture(name);
  EXPECT_GT(box.size(), 8U);
  if (box.size() <= 8) {
    return {};
  }
  EXPECT_EQ(box.substr(4, 4), "emsg");
  const std::span<const std::uint8_t> bytes(
      reinterpret_cast<const std::uint8_t*>(box.data()), box.size());
  const auto payload = bytes.subspan(8);
  const auto emsg = demux::ParseEmsg(payload);
  EXPECT_TRUE(emsg.ok()) << emsg.status();
  if (!emsg.ok()) {
    return {};
  }
  EXPECT_EQ(emsg->version, 1);
  const auto signals = Scte35SignalsFromEmsg(
      emsg->scheme, emsg->message,
      MediaTime::FromMicroseconds(
          static_cast<std::int64_t>(emsg->time * 1000000 / emsg->timescale)),
      emsg->event_duration == 0xFFFFFFFF
          ? TimeDelta::Unknown()
          : TimeDelta::FromMicroseconds(
                static_cast<std::int64_t>(std::uint64_t{emsg->event_duration} *
                                          1000000 / emsg->timescale)));
  EXPECT_TRUE(signals.ok()) << signals.status();
  return signals.ok() ? *signals : std::vector<Scte35TimedSignal>{};
}

TEST(DashScte35FixtureTest, LivesimSpliceInsertsInTheXmlScheme) {
  const auto parsed =
      ParseDashMpd(ReadFixture("livesim2-scte35-insert-xml.mpd"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(parsed->ad_breaks, (std::vector<AdBreak>{
                                   Break("scte35-30", 30, 15),
                                   Break("scte35-90", 90, 20),
                               }));
}

TEST(DashScte35FixtureTest, LivesimTimeSignalsInTheXmlPlusBinaryScheme) {
  const auto parsed =
      ParseDashMpd(ReadFixture("livesim2-scte35-timesignal-bin.mpd"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(parsed->ad_breaks, (std::vector<AdBreak>{
                                   Break("scte35-30", 30, 15),
                                   Break("scte35-1048606", 30, 15),
                               }));
}

TEST(DashScte35FixtureTest, LivesimTimeSignalsInTheXmlScheme) {
  const auto parsed =
      ParseDashMpd(ReadFixture("livesim2-scte35-timesignal-xml.mpd"));
  ASSERT_TRUE(parsed.ok()) << parsed.status();
  EXPECT_EQ(parsed->ad_breaks, (std::vector<AdBreak>{
                                   Break("scte35-30", 30, 15),
                                   Break("scte35-1048606", 30, 15),
                               }));
}

TEST(DashScte35FixtureTest, LivesimTimeSignalsInEmsgBoxes) {
  std::vector<Scte35TimedSignal> signals =
      SignalsFromEmsgFixture("livesim2-scte35-v300-11.emsg");
  const std::vector<Scte35TimedSignal> end =
      SignalsFromEmsgFixture("livesim2-scte35-v300-18.emsg");
  signals.insert(signals.end(), end.begin(), end.end());
  EXPECT_EQ(AdBreaksFromScte35(signals), (std::vector<AdBreak>{
                                             Break("scte35-30", 30, 15),
                                             Break("scte35-1048606", 30, 15),
                                         }));
}

}
}
