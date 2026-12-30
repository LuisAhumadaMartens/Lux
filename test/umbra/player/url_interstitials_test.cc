#include "umbra/player/url_interstitials.h"

#include <cmath>
#include <optional>
#include <string>
#include <utility>

#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/url_player_types.h"
#include "umbra/settings/settings_keys.h"

namespace umbra::player::internal {
namespace {

using penumbra::MediaTime;
using penumbra::TimeDelta;
using Policy = settings::AdsSeekPlaySkippedBreaks;

penumbra::UrlInterstitial Marker(std::string id, int start,
                                 bool restrict_jump = false) {
  return {.id = std::move(id),
          .start = MediaTime::FromSeconds(start),
          .duration = TimeDelta::Unknown(),
          .resume_offset = TimeDelta::Unknown(),
          .restrict_skip = false,
          .restrict_jump = restrict_jump};
}

TEST(UrlInterstitialsTest,
     ReportsScheduleBeforeActivationAndKeepsUnknownTimes) {
  UrlInterstitials breaks;
  penumbra::UrlMediaDescription report;
  report.interstitials = {Marker("mid", 10)};
  breaks.Update(report);
  const auto table = breaks.Breaks();
  ASSERT_EQ(table.size(), 1U);
  EXPECT_EQ(table[0].id, "mid");
  EXPECT_DOUBLE_EQ(table[0].start, 10);
  EXPECT_DOUBLE_EQ(table[0].content_start, 10);
  EXPECT_TRUE(std::isnan(table[0].end));
  EXPECT_TRUE(std::isnan(table[0].content_resume));
  EXPECT_FALSE(breaks.ActiveBreak());
  EXPECT_TRUE(breaks.Elapsed().is_unknown());

  auto& marker = report.interstitials.front();
  marker.duration = TimeDelta::FromSeconds(5);
  marker.resume_offset = TimeDelta::FromSeconds(2);
  marker.restrict_skip = true;
  report.active_interstitial_id = "mid";
  report.interstitial_time = MediaTime::FromMilliseconds(1500);
  breaks.Update(report);
  const auto active = breaks.ActiveBreak();
  ASSERT_TRUE(active);
  EXPECT_DOUBLE_EQ(active->end, 15);
  EXPECT_DOUBLE_EQ(active->content_resume, 12);
  EXPECT_TRUE(active->restrict_skip);
  EXPECT_EQ(breaks.Elapsed(), MediaTime::FromMilliseconds(1500));
  report.active_interstitial_id.reset();
  breaks.Update(report);
  EXPECT_FALSE(breaks.ActiveBreak());
  EXPECT_TRUE(breaks.Elapsed().is_unknown());
  EXPECT_EQ(breaks.Breaks().size(), 1U);
}

TEST(UrlInterstitialsTest, EnforcesMandatoryAndLastBreaksInContentTimeOrder) {
  UrlInterstitials breaks;
  penumbra::UrlMediaDescription report;
  report.interstitials = {Marker("last", 30), Marker("unchosen", 20),
                          Marker("mandatory", 10, true)};
  breaks.Update(report);
  EXPECT_EQ(breaks.CrossedBySeek(MediaTime::Zero(), MediaTime::FromSeconds(40),
                                 Policy::kLast),
            MediaTime::FromSeconds(10));
  EXPECT_FALSE(breaks.ContinueSeek(MediaTime::FromSeconds(10)));
  report.active_interstitial_id = "mandatory";
  breaks.Update(report);
  EXPECT_FALSE(breaks.ContinueSeek(MediaTime::FromSeconds(10)));
  report.active_interstitial_id.reset();
  breaks.Update(report);
  EXPECT_EQ(breaks.ContinueSeek(MediaTime::FromSeconds(10)),
            MediaTime::FromSeconds(30));
  report.active_interstitial_id = "last";
  breaks.Update(report);
  report.active_interstitial_id.reset();
  breaks.Update(report);
  EXPECT_EQ(breaks.ContinueSeek(MediaTime::FromSeconds(30)),
            MediaTime::FromSeconds(40));
  EXPECT_FALSE(breaks.ContinueSeek(MediaTime::FromSeconds(40)));
  EXPECT_FALSE(breaks.CrossedBySeek(MediaTime::Zero(),
                                    MediaTime::FromSeconds(40), Policy::kAll));
}

TEST(UrlInterstitialsTest, RemovedBreakAndNewUserSeekReplacePendingWork) {
  UrlInterstitials breaks;
  penumbra::UrlMediaDescription report;
  report.interstitials = {Marker("must", 10, true), Marker("later", 30)};
  breaks.Update(report);
  EXPECT_EQ(breaks.CrossedBySeek(MediaTime::Zero(), MediaTime::FromSeconds(40),
                                 Policy::kNone),
            MediaTime::FromSeconds(10));
  report.interstitials.erase(report.interstitials.begin());
  breaks.Update(report);
  EXPECT_EQ(breaks.ContinueSeek(MediaTime::FromSeconds(10)),
            MediaTime::FromSeconds(40));
  report.interstitials = {Marker("new", 20)};
  breaks.Update(report);
  EXPECT_EQ(breaks.CrossedBySeek(MediaTime::Zero(), MediaTime::FromSeconds(30),
                                 Policy::kAll),
            MediaTime::FromSeconds(20));
  EXPECT_FALSE(breaks.CrossedBySeek(MediaTime::FromSeconds(20),
                                    MediaTime::Zero(), Policy::kAll));
  EXPECT_FALSE(breaks.ContinueSeek(MediaTime::FromSeconds(21)));
}

TEST(UrlInterstitialsTest,
     RecreatedOutputAndChangingScheduleKeepTheSeekTarget) {
  UrlInterstitials breaks;
  penumbra::UrlMediaDescription report;
  report.interstitials = {Marker("first", 10), Marker("second", 20)};
  breaks.Update(report);
  EXPECT_EQ(breaks.CrossedBySeek(MediaTime::Zero(), MediaTime::FromSeconds(30),
                                 Policy::kAll),
            MediaTime::FromSeconds(10));
  report.active_interstitial_id = "first";
  breaks.Update(report);
  breaks.Interrupt();
  EXPECT_FALSE(breaks.ActiveBreak());
  EXPECT_FALSE(breaks.HasBreaks());
  EXPECT_FALSE(breaks.ContinueSeek(MediaTime::FromSeconds(10)));
  breaks.Update(report);
  report.active_interstitial_id.reset();
  report.interstitials[1].start = MediaTime::FromSeconds(23);
  breaks.Update(report);
  EXPECT_EQ(breaks.ContinueSeek(MediaTime::FromSeconds(10)),
            MediaTime::FromSeconds(23));
  report.interstitials[1].start = MediaTime::FromSeconds(24);
  breaks.Update(report);
  EXPECT_EQ(breaks.ContinueSeek(MediaTime::FromSeconds(23)),
            MediaTime::FromSeconds(24));
  EXPECT_FALSE(breaks.ContinueSeek(MediaTime::FromSeconds(25)));
  report.active_interstitial_id = "second";
  breaks.Update(report);
  EXPECT_FALSE(breaks.ContinueSeek(MediaTime::FromSeconds(24)));
  report.active_interstitial_id.reset();
  breaks.Update(report);
  EXPECT_EQ(breaks.ContinueSeek(MediaTime::FromSeconds(24)),
            MediaTime::FromSeconds(30));
}

TEST(UrlInterstitialsTest, RetainsAnActiveMandatoryBreakAcrossInterruption) {
  UrlInterstitials breaks;
  penumbra::UrlMediaDescription report;
  report.interstitials = {Marker("mandatory", 10, true)};
  report.active_interstitial_id = "mandatory";
  breaks.Update(report);

  breaks.Interrupt();
  report.active_interstitial_id.reset();
  breaks.Update(report);

  EXPECT_EQ(breaks.CrossedBySeek(MediaTime::FromSeconds(15),
                                 MediaTime::FromSeconds(30), Policy::kNone),
            MediaTime::FromSeconds(10));
}

TEST(UrlInterstitialsTest, AnOvershotMandatoryBreakAppliesToAReplacementSeek) {
  UrlInterstitials breaks;
  penumbra::UrlMediaDescription report;
  report.interstitials = {Marker("mandatory", 10, true)};
  breaks.Update(report);
  EXPECT_EQ(breaks.CrossedBySeek(MediaTime::Zero(), MediaTime::FromSeconds(20),
                                 Policy::kNone),
            MediaTime::FromSeconds(10));
  EXPECT_FALSE(breaks.ContinueSeek(MediaTime::FromSeconds(15)));
  EXPECT_EQ(breaks.CrossedBySeek(MediaTime::FromSeconds(15),
                                 MediaTime::FromSeconds(12), Policy::kNone),
            MediaTime::FromSeconds(10));
  EXPECT_EQ(breaks.CrossedBySeek(MediaTime::FromSeconds(11),
                                 MediaTime::FromSeconds(30), Policy::kNone),
            MediaTime::FromSeconds(10));
  report.active_interstitial_id = "mandatory";
  breaks.Update(report);
  report.active_interstitial_id.reset();
  breaks.Update(report);
  EXPECT_EQ(breaks.ContinueSeek(MediaTime::FromSeconds(11)),
            MediaTime::FromSeconds(30));
}

}
}
