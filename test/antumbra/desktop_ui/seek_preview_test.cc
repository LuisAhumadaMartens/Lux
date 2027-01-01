#include "lux/desktop_ui/seek_preview.h"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

constexpr Rect kLine{100, 400, 600, 6};

float CharacterWidth(std::string_view text) {
  float width = 0;
  for (const char byte : text) {
    if ((static_cast<unsigned char>(byte) & 0xC0U) != 0x80U) {
      width += 10;
    }
  }
  return width;
}

TEST(SeekPreviewTest, TheCentreFollowsThePointerAndStaysSixtyFromEachEnd) {
  EXPECT_FLOAT_EQ(SeekPreviewCentre(kLine, 0.5, false, {}), 400);
  EXPECT_FLOAT_EQ(SeekPreviewCentre(kLine, 0, false, {}), 160);
  EXPECT_FLOAT_EQ(SeekPreviewCentre(kLine, 1, false, {}), 640);
  EXPECT_FLOAT_EQ(SeekPreviewCentre(kLine, 0.05, false, {}), 160);
  EXPECT_FLOAT_EQ(SeekPreviewCentre(kLine, 0.25, true, {}), 550);
  EXPECT_FLOAT_EQ(SeekPreviewCentre(kLine, 1, true, {}), 160);
  EXPECT_FLOAT_EQ(SeekPreviewCentre(kLine, 0, false, {.finger = true}), 180);
  EXPECT_FLOAT_EQ(SeekPreviewCentre(Rect{0, 0, 100, 4}, 0.1, false, {}), 50);
  EXPECT_FLOAT_EQ(
      SeekPreviewCentre(Rect{0, 0, 1200, 4}, 0, false, {.scale = 1.5F}), 90);
}

TEST(SeekPreviewTest, TheLowerEdgeIsFourteenAboveTheLine) {
  EXPECT_FLOAT_EQ(SeekPreviewBottom(kLine, {}), 386);
  EXPECT_FLOAT_EQ(SeekPreviewBottom(kLine, {.scale = 1.5F}), 379);
  EXPECT_FLOAT_EQ(SeekPreviewBottom(kLine, {.finger = true}), 366);
  EXPECT_FLOAT_EQ(SeekPreviewBottom(kLine, {.edge = true}), 350);
  EXPECT_FLOAT_EQ(SeekPreviewBottom(kLine, {.finger = true, .edge = true}),
                  343);
}

TEST(SeekPreviewTest, AnAdMarkNotYetPassedIsMarked) {
  const std::vector<umbra::ui::AdTimelineMarker> marks = {
      {.start_us = 40'000'000, .duration_us = 10'000'000}};
  AdMarkQuery query{.position = 45'000'000,
                    .playhead = 0,
                    .start = 0,
                    .end = 100'000'000,
                    .width = 1000};
  EXPECT_TRUE(AdMarkAt(marks, query));
  query.position = 39'600'000;
  EXPECT_TRUE(AdMarkAt(marks, query));
  query.position = 30'000'000;
  EXPECT_FALSE(AdMarkAt(marks, query));
  query.position = 45'000'000;
  query.playhead = 60'000'000;
  EXPECT_FALSE(AdMarkAt(marks, query));
  query.playhead = 0;
  std::vector<umbra::ui::AdTimelineMarker> played = marks;
  played[0].played = true;
  EXPECT_FALSE(AdMarkAt(played, query));
}

TEST(SeekPreviewTest, CaptionsHideUnderFourHundredEightyWhileAFingerDrags) {
  EXPECT_TRUE(PreviewHidesCaptions(true, 479));
  EXPECT_FALSE(PreviewHidesCaptions(true, 480));
  EXPECT_FALSE(PreviewHidesCaptions(false, 320));
}

TEST(SeekPreviewTest, ALongNameEndsInAnEllipsisWithinTheWidth) {
  EXPECT_EQ(FitPreviewName("Opening", kSeekPreviewNameWidth, CharacterWidth),
            "Opening");
  const std::string fitted =
      FitPreviewName("A chapter whose name is far too long",
                     kSeekPreviewNameWidth, CharacterWidth);
  EXPECT_EQ(fitted, "A chapter who\xE2\x80\xA6");
  EXPECT_LE(CharacterWidth(fitted), kSeekPreviewNameWidth);
  const std::string arabic = FitPreviewName(
      "\xD9\x86\xD9\x87\xD8\xA7\xD9\x8A\xD8\xA9 \xD8\xA7\xD9\x84\xD9\x81"
      "\xD9\x8A\xD9\x84\xD9\x85 \xD8\xA7\xD9\x84\xD8\xB7\xD9\x88\xD9\x8A\xD9"
      "\x84\xD8\xA9 \xD8\xAC\xD8\xAF\xD8\xA7",
      kSeekPreviewNameWidth, CharacterWidth);
  EXPECT_LE(CharacterWidth(arabic), kSeekPreviewNameWidth);
  EXPECT_TRUE(arabic.ends_with(kSeekPreviewEllipsis));
}

TEST(SeekPreviewTest, TheTimeIsRoundedToTheNearestSecond) {
  EXPECT_EQ(RoundToSecond(1'499'999), 1'000'000);
  EXPECT_EQ(RoundToSecond(1'500'000), 2'000'000);
  EXPECT_EQ(RoundToSecond(-3), 0);
}

TEST(SeekPreviewTest, TheNumbersAreTheApprovedDesigns) {
  EXPECT_FLOAT_EQ(kSeekPreviewTextSize, 12);
  EXPECT_FLOAT_EQ(kSeekPreviewNameWidth, 148);
  EXPECT_FLOAT_EQ(kSeekPreviewNameGap, 1);
  EXPECT_FLOAT_EQ(kSeekPreviewAbove, 14);
  EXPECT_FLOAT_EQ(kSeekPreviewEndClearance, 60);
  EXPECT_EQ(kSeekPreviewFadeUs, 120'000);
  EXPECT_FLOAT_EQ(kSeekPreviewCaptionGap, 5);
  EXPECT_FLOAT_EQ(kSeekPreviewShadowOffset, 1);
  EXPECT_FLOAT_EQ(kSeekPreviewShadowSigma, 1.5F);
}

}
}
