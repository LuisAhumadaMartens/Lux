#include "umbra/player/text_track.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "gtest/gtest.h"

namespace umbra::player {
namespace {

TextCue Cue(uint64_t id, double start, double end) {
  TextCue cue;
  cue.id = id;
  cue.start_time = start;
  cue.end_time = end;
  cue.runs.push_back({.text = std::to_string(id),
                      .voice = "",
                      .language = "",
                      .classes = {},
                      .timestamp = 0.0,
                      .has_timestamp = false,
                      .bold = false,
                      .italic = false,
                      .underline = false,
                      .font_family = "",
                      .font_size = 0.0,
                      .foreground_argb = 0,
                      .has_foreground_color = false,
                      .color = "",
                      .emphasis = {}});
  return cue;
}

TEST(TextTrackTest, LegacyPositionalCueKeepsEveryFieldAndGrowsLeft) {
  const TextCue cue(1, 2.0, 3.0, {}, "region", 4.0, 5.0, 6.0, "end",
                    "line-left", "center", false, false, 7.0, 8.0, true, true,
                    true, "reading", AssCuePlacement::kPositioned, 9.0, 10.0,
                    true, true, true, 0x11223344, 11.0, 12.0, 13.0, 14.0, 15.0);
  EXPECT_EQ(cue.id, 1U);
  EXPECT_EQ(cue.start_time, 2.0);
  EXPECT_EQ(cue.end_time, 3.0);
  EXPECT_TRUE(cue.runs.empty());
  EXPECT_EQ(cue.region, "region");
  EXPECT_EQ(cue.line, 4.0);
  EXPECT_EQ(cue.position, 5.0);
  EXPECT_EQ(cue.size, 6.0);
  EXPECT_EQ(cue.alignment, "end");
  EXPECT_EQ(cue.position_alignment, "line-left");
  EXPECT_EQ(cue.line_alignment, "center");
  EXPECT_FALSE(cue.snap_to_lines);
  EXPECT_FALSE(cue.line_auto);
  EXPECT_EQ(cue.fade_in_seconds, 7.0);
  EXPECT_EQ(cue.fade_out_seconds, 8.0);
  EXPECT_TRUE(cue.vertical);
  EXPECT_TRUE(cue.size_is_region_extent);
  EXPECT_TRUE(cue.right_to_left);
  EXPECT_EQ(cue.ruby_annotation, "reading");
  EXPECT_EQ(cue.ass_placement, AssCuePlacement::kPositioned);
  EXPECT_EQ(cue.ass_script_height, 9.0);
  EXPECT_EQ(cue.font_size_basis_height, 10.0);
  EXPECT_TRUE(cue.constrain_size_to_anchor);
  EXPECT_TRUE(cue.has_region_box);
  EXPECT_TRUE(cue.has_region_background);
  EXPECT_EQ(cue.region_background_argb, 0x11223344U);
  EXPECT_EQ(cue.line_height, 11.0);
  EXPECT_EQ(cue.region_x_percent, 12.0);
  EXPECT_EQ(cue.region_y_percent, 13.0);
  EXPECT_EQ(cue.region_width_percent, 14.0);
  EXPECT_EQ(cue.region_height_percent, 15.0);
  EXPECT_FALSE(cue.vertical_growing_right);
}

TEST(TextTrackTest, LegacyLeadingPositionalCueKeepsItsRegionExtent) {
  const TextCue cue(1, 0.0, 2.0, {}, "region", 0.0, 50.0, 100.0, "center",
                    "auto", "start", true, true, 0.0, 0.0, true, true, false,
                    "");
  EXPECT_TRUE(cue.vertical);
  EXPECT_TRUE(cue.size_is_region_extent);
  EXPECT_FALSE(cue.right_to_left);
  EXPECT_FALSE(cue.vertical_growing_right);
}

TEST(TextTrackTest, MatchesHalfOpenCueIntervalsAndIgnoresZeroLength) {
  TextTrack track(TextTrackKind::kSubtitles, "English", "en", 4096);
  track.set_mode(TextTrackMode::kHidden);
  ASSERT_TRUE(track.AddCue(Cue(2, 1.0, 3.0)));
  ASSERT_TRUE(track.AddCue(Cue(1, 0.0, 2.0)));
  ASSERT_TRUE(track.AddCue(Cue(3, 2.0, 2.0)));
  track.Update(2.0);
  const auto active = track.active_cues();
  ASSERT_EQ(active.size(), 1U);
  EXPECT_EQ(active.front().id, 2U);
}

TEST(TextTrackTest, BorrowsEveryCueInStartOrderWhateverTheMode) {
  TextTrack track(TextTrackKind::kSubtitles, "English", "en",
                  std::size_t{1024} * 1024);
  EXPECT_EQ(track.CueCount(), 0U);
  EXPECT_EQ(track.CueAt(0), nullptr);
  TextCue later;
  later.id = 1;
  later.start_time = 5.0;
  later.end_time = 6.0;
  TextCue earlier;
  earlier.id = 2;
  earlier.start_time = 1.0;
  earlier.end_time = 2.0;
  ASSERT_TRUE(track.AddCue(std::move(later)));
  ASSERT_TRUE(track.AddCue(std::move(earlier)));
  ASSERT_EQ(track.CueCount(), 2U);
  ASSERT_NE(track.CueAt(0), nullptr);
  EXPECT_EQ(track.CueAt(0)->id, 2U);
  EXPECT_EQ(track.CueAt(1)->id, 1U);
  EXPECT_EQ(track.CueAt(2), nullptr);
  EXPECT_EQ(track.ActiveCueCount(), 0U);
  track.RemoveCue(2);
  ASSERT_EQ(track.CueCount(), 1U);
  EXPECT_EQ(track.CueAt(0)->id, 1U);
}

TEST(TextTrackTest, EveryCueStringCountsAgainstTheBudget) {
  constexpr std::size_t kBudget = 4096;
  const std::string large(kBudget * 2, 'x');
  TextTrack track(TextTrackKind::kSubtitles, "English", "en", kBudget);
  EXPECT_EQ(track.MemoryBudgetBytes(), kBudget);
  uint64_t next_id = 1;
  const auto cue_with = [&next_id](auto&& fill) {
    TextCue cue;
    cue.id = next_id++;
    cue.end_time = 1.0;
    cue.runs.emplace_back();
    fill(cue);
    return cue;
  };
  EXPECT_FALSE(
      track.AddCue(cue_with([&](TextCue& cue) { cue.alignment = large; })));
  EXPECT_FALSE(track.AddCue(
      cue_with([&](TextCue& cue) { cue.position_alignment = large; })));
  EXPECT_FALSE(track.AddCue(
      cue_with([&](TextCue& cue) { cue.line_alignment = large; })));
  EXPECT_FALSE(track.AddCue(
      cue_with([&](TextCue& cue) { cue.runs.front().font_family = large; })));
  EXPECT_FALSE(track.AddCue(cue_with(
      [&](TextCue& cue) { cue.runs.front().classes = {"small", large}; })));
  EXPECT_EQ(track.CueCount(), 0U);
  EXPECT_EQ(track.memory_usage_bytes(), 0U);
  EXPECT_TRUE(track.AddCue(cue_with([](TextCue& cue) {
    cue.runs.front().font_family = "serif";
    cue.runs.front().classes = {"loud"};
  })));
  EXPECT_LE(track.memory_usage_bytes(), kBudget);
}

TEST(TextTrackTest, DisabledTrackHasNoActiveCuesAndModeChangesNotify) {
  TextTrack track(TextTrackKind::kCaptions, "", "en", 4096);
  int changes = 0;
  auto subscription = track.AddCueChangeListener([&changes] { ++changes; });
  ASSERT_TRUE(track.AddCue(Cue(1, 1.0, 2.0)));
  track.Update(1.5);
  EXPECT_TRUE(track.active_cues().empty());
  track.set_mode(TextTrackMode::kHidden);
  ASSERT_EQ(track.active_cues().size(), 1U);
  EXPECT_EQ(changes, 1);
  track.set_mode(TextTrackMode::kDisabled);
  EXPECT_TRUE(track.active_cues().empty());
  EXPECT_EQ(changes, 2);
}

TEST(TextTrackListTest, AddsAndRemovesTracksAndSignalsChanges) {
  TextTrackList tracks;
  std::vector<TextTrackListEventType> events;
  auto subscription = tracks.AddEventListener(
      [&events](TextTrackListEventType event) { events.push_back(event); });
  auto track =
      std::make_shared<TextTrack>(TextTrackKind::kMetadata, "", "", 4096);
  tracks.Add(track);
  EXPECT_EQ(tracks.length(), 1U);
  EXPECT_EQ(tracks.item(0), track);
  EXPECT_TRUE(tracks.Remove(track->id()));
  EXPECT_EQ(events, (std::vector<TextTrackListEventType>{
                        TextTrackListEventType::kAddTrack,
                        TextTrackListEventType::kChange,
                        TextTrackListEventType::kRemoveTrack,
                        TextTrackListEventType::kChange}));
  EXPECT_EQ(tracks.length(), 0U);
}

TEST(TextTrackListTest, SignalsOneChangeForEachModeChange) {
  TextTrackList tracks;
  auto track =
      std::make_shared<TextTrack>(TextTrackKind::kSubtitles, "", "en", 4096);
  tracks.Add(track);
  int changes = 0;
  auto subscription = tracks.AddChangeListener([&changes] { ++changes; });
  track->set_mode(TextTrackMode::kDisabled);
  EXPECT_EQ(changes, 0);
  track->set_mode(TextTrackMode::kShowing);
  EXPECT_EQ(changes, 1);
  track->set_mode(TextTrackMode::kShowing);
  EXPECT_EQ(changes, 1);
  track->set_mode(TextTrackMode::kHidden);
  EXPECT_EQ(changes, 2);
  track->set_mode(TextTrackMode::kDisabled);
  EXPECT_EQ(changes, 3);
}

TEST(TextTrackListTest, ModeChangesReachOnlyTheListsStillHoldingTheTrack) {
  TextTrackList kept;
  TextTrackList emptied;
  auto discarded = std::make_unique<TextTrackList>();
  auto first =
      std::make_shared<TextTrack>(TextTrackKind::kSubtitles, "", "en", 4096);
  auto second =
      std::make_shared<TextTrack>(TextTrackKind::kSubtitles, "", "fr", 4096);
  kept.Add(first);
  kept.Add(second);
  emptied.Add(first);
  discarded->Add(first);
  int kept_changes = 0;
  int emptied_changes = 0;
  auto kept_subscription =
      kept.AddChangeListener([&kept_changes] { ++kept_changes; });
  auto emptied_subscription =
      emptied.AddChangeListener([&emptied_changes] { ++emptied_changes; });
  ASSERT_TRUE(emptied.Remove(first->id()));
  discarded.reset();
  EXPECT_EQ(emptied_changes, 1);

  first->set_mode(TextTrackMode::kShowing);
  second->set_mode(TextTrackMode::kShowing);
  EXPECT_EQ(kept_changes, 2);
  EXPECT_EQ(emptied_changes, 1);
}

TEST(TextTrackListTest, AModeChangeListenerMayDestroyTheOtherList) {
  auto first = std::make_unique<TextTrackList>();
  auto second = std::make_unique<TextTrackList>();
  auto track =
      std::make_shared<TextTrack>(TextTrackKind::kSubtitles, "", "en", 4096);
  first->Add(track);
  second->Add(track);
  int second_changes = 0;
  auto second_subscription =
      second->AddChangeListener([&second_changes] { ++second_changes; });
  auto first_subscription = first->AddChangeListener([&] {
    second_subscription.Cancel();
    second.reset();
  });
  track->set_mode(TextTrackMode::kShowing);
  EXPECT_EQ(second, nullptr);
  EXPECT_EQ(second_changes, 0);
}

TEST(TextTrackTest, EvictsExpiredCuesBeforeRejectingNewStorage) {
  TextCue first = Cue(1, 0.0, 1.0);
  first.runs.front().text.assign(400, 'a');
  TextTrack measure(TextTrackKind::kSubtitles, "", "", 1U << 20U);
  ASSERT_TRUE(measure.AddCue(first));
  const std::size_t budget = measure.memory_usage_bytes() * 3U / 2U;
  TextTrack track(TextTrackKind::kSubtitles, "", "", budget);
  ASSERT_TRUE(track.AddCue(std::move(first)));
  track.Update(1.0);
  TextCue second = Cue(2, 1.0, 2.0);
  second.runs.front().text.assign(400, 'b');
  ASSERT_TRUE(track.AddCue(std::move(second)));
  EXPECT_LE(track.memory_usage_bytes(), budget);
  ASSERT_EQ(track.cues().size(), 1U);
  EXPECT_EQ(track.cues().front().id, 2U);
}

TEST(TextTrackTest, RejectsCueWhenBudgetCannotHoldIt) {
  TextTrack track(TextTrackKind::kSubtitles, "", "", 64);
  EXPECT_FALSE(track.AddCue(Cue(1, 0.0, 1.0)));
  EXPECT_EQ(track.memory_usage_bytes(), 0U);
}

}
}
