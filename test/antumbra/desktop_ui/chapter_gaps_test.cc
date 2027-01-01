#include "lux/desktop_ui/chapter_gaps.h"

#include <gtest/gtest.h>

#include <vector>

#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

const std::vector<umbra::ui::Chapter> kChapters = {
    {.start_us = 0, .end_us = 30'000'000, .title = "Opening"},
    {.start_us = 30'000'000, .end_us = 60'000'000, .title = ""},
    {.start_us = 60'000'000, .end_us = 100'000'000, .title = "Credits"}};

ChapterLine Line(float gap = kChapterGap, bool rtl = false) {
  return ChapterLine{.x = 100,
                     .width = 1000,
                     .rtl = rtl,
                     .window_start = 0,
                     .window_end = 100'000'000,
                     .gap = gap};
}

TEST(ChapterGapsTest, TheGapIsThreePixelsOnThinLinesAndFourOnThicker) {
  EXPECT_FLOAT_EQ(ChapterGapWidth(3, 1), 3);
  EXPECT_FLOAT_EQ(ChapterGapWidth(5, 1), 3);
  EXPECT_FLOAT_EQ(ChapterGapWidth(6, 1), 4);
  EXPECT_FLOAT_EQ(ChapterGapWidth(4, 1.5F), 4.5F);
}

TEST(ChapterGapsTest, EachInnerBoundaryIsOneGapCentredOnIt) {
  const std::vector<LineSpan> gaps = ChapterGaps(Line(), kChapters, {});
  ASSERT_EQ(gaps.size(), 2U);
  EXPECT_EQ(gaps[0], (LineSpan{.start = 398, .end = 402}));
  EXPECT_EQ(gaps[1], (LineSpan{.start = 698, .end = 702}));
  const std::vector<LineSpan> mirrored =
      ChapterGaps(Line(kChapterGap, true), kChapters, {});
  ASSERT_EQ(mirrored.size(), 2U);
  EXPECT_EQ(mirrored[0], (LineSpan{.start = 498, .end = 502}));
  EXPECT_EQ(mirrored[1], (LineSpan{.start = 798, .end = 802}));
}

TEST(ChapterGapsTest, PiecesLeaveOutEveryGapAndKeepTheWholeLineEnds) {
  const std::vector<LineSpan> gaps = ChapterGaps(Line(3), kChapters, {});
  const std::vector<LineSpan> pieces = LinePieces(100, 1000, gaps);
  ASSERT_EQ(pieces.size(), 3U);
  EXPECT_FLOAT_EQ(pieces[0].start, 100);
  EXPECT_FLOAT_EQ(pieces[0].end, 398.5F);
  EXPECT_FLOAT_EQ(pieces[1].start, 401.5F);
  EXPECT_FLOAT_EQ(pieces[1].end, 698.5F);
  EXPECT_FLOAT_EQ(pieces[2].start, 701.5F);
  EXPECT_FLOAT_EQ(pieces[2].end, 1100);
}

TEST(ChapterGapsTest, ACutNearAnAdsClearSpaceIsLeftOut) {
  const std::vector<LineSpan> near = {LineSpan{.start = 405, .end = 420}};
  const std::vector<LineSpan> gaps = ChapterGaps(Line(), kChapters, near);
  ASSERT_EQ(gaps.size(), 1U);
  EXPECT_EQ(gaps[0], (LineSpan{.start = 698, .end = 702}));
  const std::vector<LineSpan> before = {LineSpan{.start = 370, .end = 383}};
  EXPECT_EQ(ChapterGaps(Line(), kChapters, before).size(), 1U);
  const std::vector<LineSpan> far = {LineSpan{.start = 419, .end = 430}};
  EXPECT_EQ(ChapterGaps(Line(), kChapters, far).size(), 2U);
}

TEST(ChapterGapsTest, NoChaptersOnLiveInAdsOrUnder240) {
  umbra::ui::ViewModel view_model;
  view_model.progress.segments = umbra::ui::ProgressSegments::kChapters;
  EXPECT_TRUE(ChaptersDrawn(view_model, 640));
  EXPECT_TRUE(ChaptersDrawn(view_model, 240));
  EXPECT_FALSE(ChaptersDrawn(view_model, 239));
  view_model.seek_bar.live = true;
  EXPECT_FALSE(ChaptersDrawn(view_model, 640));
  view_model.seek_bar.live = false;
  view_model.modes.ad_active = true;
  EXPECT_FALSE(ChaptersDrawn(view_model, 640));
  view_model.modes.ad_active = false;
  view_model.progress.segments = umbra::ui::ProgressSegments::kNone;
  EXPECT_FALSE(ChaptersDrawn(view_model, 640));
}

TEST(ChapterGapsTest, ContentWithoutChaptersKeepsTheWholeLine) {
  EXPECT_TRUE(ChapterGaps(Line(), {}, {}).empty());
  const std::vector<umbra::ui::Chapter> one = {
      {.start_us = 0, .end_us = 100'000'000, .title = "All"}};
  EXPECT_TRUE(ChapterGaps(Line(), one, {}).empty());
  EXPECT_EQ(LinePieces(100, 1000, {}).size(), 1U);
}

TEST(ChapterGapsTest, TheTitleIsTheChapterUnderThePoint) {
  EXPECT_EQ(ChapterTitleAt(kChapters, 10'000'000), "Opening");
  EXPECT_EQ(ChapterTitleAt(kChapters, 45'000'000), "");
  EXPECT_EQ(ChapterTitleAt(kChapters, 200'000'000), "");
}

}
}
