#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "umbra/text/caption_layout.h"

namespace umbra::text {
namespace {

constexpr float kViewportWidth = 640.0F;
constexpr float kViewportHeight = 360.0F;
constexpr float kLineHeight = 24.0F;
constexpr float kOnePixel = 1.0F;
constexpr float kEpsilon = 0.001F;

bool Overlaps(const CaptionRect& lhs, const CaptionRect& rhs) {
  return lhs.x < rhs.x + rhs.width - kEpsilon &&
         rhs.x < lhs.x + lhs.width - kEpsilon &&
         lhs.y < rhs.y + rhs.height - kEpsilon &&
         rhs.y < lhs.y + lhs.height - kEpsilon;
}

bool WithinViewport(const CaptionRect& box) {
  return box.x >= -kEpsilon && box.y >= -kEpsilon &&
         box.x + box.width <= kViewportWidth + kEpsilon &&
         box.y + box.height <= kViewportHeight + kEpsilon;
}

bool ClearOf(const CaptionRect& box, const std::vector<CaptionRect>& output) {
  return std::ranges::none_of(
      output, [&](const CaptionRect& other) { return Overlaps(box, other); });
}

float BoxLeft(const CaptionCueLayout& cue) {
  const float position = kViewportWidth * cue.position_percent / 100.0F;
  switch (cue.alignment) {
    case CaptionAlignment::kStart:
      return position;
    case CaptionAlignment::kCentre:
      return position - (cue.width / 2.0F);
    case CaptionAlignment::kEnd:
      return position - cue.width;
  }
  return position;
}

std::optional<CaptionRect> SpecSnapToLines(const CaptionCueLayout& cue,
                                           const std::vector<CaptionRect>& out,
                                           CaptionRect box) {
  float step = cue.line_height;
  const int line = *cue.snap_line;
  float position = step * static_cast<float>(line);
  if (line < 0) {
    position += kViewportHeight;
    step = -step;
  }
  const CaptionRect specified{
      .x = box.x, .y = position, .width = box.width, .height = box.height};
  box = specified;
  bool switched = false;
  while (true) {
    if (ClearOf(box, out) && WithinViewport(box)) {
      return box;
    }
    const bool beyond =
        step < 0 ? box.y < -kEpsilon
                 : box.y + cue.line_height > kViewportHeight + kEpsilon;
    if (beyond) {
      if (switched) {
        return std::nullopt;
      }
      box = specified;
      step = -step;
      switched = true;
      continue;
    }
    box.y += step;
  }
}

std::optional<CaptionRect> SpecFreePosition(const CaptionCueLayout& cue,
                                            const std::vector<CaptionRect>& out,
                                            CaptionRect box) {
  const float anchor = kViewportHeight * *cue.line_percent / 100.0F;
  switch (cue.line_alignment) {
    case CaptionAlignment::kStart:
      box.y = anchor;
      break;
    case CaptionAlignment::kCentre:
      box.y = anchor - (box.height / 2.0F);
      break;
    case CaptionAlignment::kEnd:
      box.y = anchor - box.height;
      break;
  }
  if (ClearOf(box, out) && WithinViewport(box)) {
    return box;
  }
  std::vector<float> xs = {box.x, 0.0F, kViewportWidth - box.width};
  std::vector<float> ys = {box.y, 0.0F, kViewportHeight - box.height};
  for (const CaptionRect& other : out) {
    xs.push_back(other.x + other.width);
    xs.push_back(other.x - box.width);
    ys.push_back(other.y + other.height);
    ys.push_back(other.y - box.height);
  }
  std::optional<CaptionRect> best;
  float best_distance = std::numeric_limits<float>::max();
  for (const float y : ys) {
    for (const float x : xs) {
      const CaptionRect candidate{
          .x = x, .y = y, .width = box.width, .height = box.height};
      if (!ClearOf(candidate, out) || !WithinViewport(candidate)) {
        continue;
      }
      const float distance =
          std::hypot(candidate.x - box.x, candidate.y - box.y);
      const bool nearer = distance < best_distance - kEpsilon;
      const bool tied = std::fabs(distance - best_distance) <= kEpsilon;
      const bool higher =
          best.has_value() && (candidate.y < best->y - kEpsilon ||
                               (std::fabs(candidate.y - best->y) <= kEpsilon &&
                                candidate.x < best->x - kEpsilon));
      if (!best.has_value() || nearer || (tied && higher)) {
        best = candidate;
        best_distance = distance;
      }
    }
  }
  return best;
}

struct SpecResult {
  std::size_t cue_index = 0;
  CaptionRect box;
};

std::vector<SpecResult> SpecLayout(const std::vector<CaptionCueLayout>& cues) {
  std::vector<SpecResult> results;
  std::vector<CaptionRect> output;
  for (std::size_t index = 0; index < cues.size(); ++index) {
    const CaptionCueLayout& cue = cues[index];
    const CaptionRect initial{
        .x = BoxLeft(cue), .y = 0, .width = cue.width, .height = cue.height};
    const std::optional<CaptionRect> placed =
        cue.snap_line.has_value() ? SpecSnapToLines(cue, output, initial)
                                  : SpecFreePosition(cue, output, initial);
    if (placed.has_value()) {
      results.push_back({.cue_index = index, .box = *placed});
      output.push_back(*placed);
    }
  }
  return results;
}

std::vector<PositionedCaption> Layout(
    const std::vector<CaptionCueLayout>& cues) {
  CaptionLayoutInput input;
  input.viewport_width = kViewportWidth;
  input.viewport_height = kViewportHeight;
  input.cues = cues;
  return LayoutCaptions(input);
}

std::string Describe(const std::vector<CaptionCueLayout>& cues) {
  std::string text;
  for (const CaptionCueLayout& cue : cues) {
    text += "{w=" + std::to_string(cue.width) +
            " h=" + std::to_string(cue.height) +
            " pos=" + std::to_string(cue.position_percent) +
            " align=" + std::to_string(static_cast<int>(cue.alignment));
    if (cue.snap_line.has_value()) {
      text += " snap=" + std::to_string(*cue.snap_line);
    } else {
      text += " line%=" + std::to_string(*cue.line_percent) +
              " lalign=" + std::to_string(static_cast<int>(cue.line_alignment));
    }
    text += "} ";
  }
  return text;
}

void ExpectMatchesSpec(const std::vector<CaptionCueLayout>& cues) {
  const std::vector<SpecResult> expected = SpecLayout(cues);
  const std::vector<PositionedCaption> actual = Layout(cues);
  ASSERT_EQ(actual.size(), expected.size()) << Describe(cues);
  for (std::size_t index = 0; index < expected.size(); ++index) {
    EXPECT_EQ(actual[index].cue_index, expected[index].cue_index)
        << Describe(cues);
    EXPECT_NEAR(actual[index].box.x, expected[index].box.x, kOnePixel)
        << "cue " << index << " x: " << Describe(cues);
    EXPECT_NEAR(actual[index].box.y, expected[index].box.y, kOnePixel)
        << "cue " << index << " y: " << Describe(cues);
  }
}

CaptionCueLayout SnapCue(int line, float width, int lines, float position) {
  CaptionCueLayout cue;
  cue.width = width;
  cue.height = kLineHeight * static_cast<float>(lines);
  cue.line_height = kLineHeight;
  cue.position_percent = position;
  cue.snap_line = line;
  return cue;
}

CaptionCueLayout FreeCue(float line_percent, CaptionAlignment line_alignment,
                         float width, int lines, float position) {
  CaptionCueLayout cue;
  cue.width = width;
  cue.height = kLineHeight * static_cast<float>(lines);
  cue.line_height = kLineHeight;
  cue.position_percent = position;
  cue.line_percent = line_percent;
  cue.line_alignment = line_alignment;
  return cue;
}

TEST(WebVttSpecLayoutTest, DefaultLineSitsOnTheBottomEdge) {
  const std::vector<CaptionCueLayout> cues = {SnapCue(-1, 200, 1, 50)};
  const auto result = Layout(cues);
  ASSERT_EQ(result.size(), 1U);
  EXPECT_NEAR(result[0].box.x, 220.0F, kOnePixel);
  EXPECT_NEAR(result[0].box.y, 336.0F, kOnePixel);
}

TEST(WebVttSpecLayoutTest, MultilineCueEndsOnTheBottomEdge) {
  const std::vector<CaptionCueLayout> cues = {SnapCue(-1, 200, 3, 50)};
  const auto result = Layout(cues);
  ASSERT_EQ(result.size(), 1U);
  EXPECT_NEAR(result[0].box.y, 288.0F, kOnePixel);
}

TEST(WebVttSpecLayoutTest, PositiveLineCountsFromTheTop) {
  const std::vector<CaptionCueLayout> cues = {SnapCue(2, 200, 1, 50)};
  const auto result = Layout(cues);
  ASSERT_EQ(result.size(), 1U);
  EXPECT_NEAR(result[0].box.y, 48.0F, kOnePixel);
}

TEST(WebVttSpecLayoutTest, SecondOverlappingCueStacksAboveTheFirst) {
  const std::vector<CaptionCueLayout> cues = {SnapCue(-1, 200, 1, 50),
                                              SnapCue(-1, 300, 2, 50)};
  const auto result = Layout(cues);
  ASSERT_EQ(result.size(), 2U);
  EXPECT_NEAR(result[1].box.y, 288.0F, kOnePixel);
}

TEST(WebVttSpecLayoutTest, FreePositionPicksTheNearestClearSlot) {
  const std::vector<CaptionCueLayout> cues = {
      FreeCue(50, CaptionAlignment::kStart, 300, 4, 20),
      FreeCue(50, CaptionAlignment::kStart, 300, 1, 20)};
  const auto spec = SpecLayout(cues);
  ASSERT_EQ(spec.size(), 2U);
  EXPECT_NEAR(spec[1].box.y, 156.0F, kOnePixel);
  ExpectMatchesSpec(cues);
}

class Lcg {
 public:
  explicit Lcg(std::uint32_t seed) : state_(seed) {}

  std::uint32_t Next(std::uint32_t bound) {
    state_ = (state_ * 1664525U) + 1013904223U;
    return (state_ >> 8U) % bound;
  }

 private:
  std::uint32_t state_;
};

CaptionAlignment AlignmentOf(std::uint32_t value) {
  constexpr std::array kAll = {CaptionAlignment::kStart,
                               CaptionAlignment::kCentre,
                               CaptionAlignment::kEnd};
  return kAll.at(value % kAll.size());
}

CaptionCueLayout RandomCue(Lcg& random, bool snapped) {
  constexpr std::array kPositions = {0.0F, 25.0F, 50.0F, 75.0F, 100.0F};
  constexpr std::array kWidths = {80.0F, 160.0F, 240.0F, 320.0F};
  const float width = kWidths.at(random.Next(kWidths.size()));
  const int lines = 1 + static_cast<int>(random.Next(3));
  const float position = kPositions.at(random.Next(kPositions.size()));
  CaptionCueLayout cue;
  if (snapped) {
    cue =
        SnapCue(static_cast<int>(random.Next(13)) - 8, width, lines, position);
  } else {
    cue = FreeCue(static_cast<float>(random.Next(101)),
                  AlignmentOf(random.Next(3)), width, lines, position);
  }
  cue.alignment = AlignmentOf(random.Next(3));
  const float position_left = BoxLeft(cue);
  if (position_left < 0 || position_left + width > kViewportWidth) {
    cue.alignment = CaptionAlignment::kCentre;
    cue.position_percent = 50;
  }
  return cue;
}

TEST(WebVttSpecLayoutTest, SnapToLinesMatrixMatchesTheSpecAlgorithm) {
  Lcg random(7U);
  for (int scenario = 0; scenario < 300; ++scenario) {
    std::vector<CaptionCueLayout> cues;
    const std::uint32_t count = 1 + random.Next(5);
    cues.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
      cues.push_back(RandomCue(random, true));
    }
    ExpectMatchesSpec(cues);
  }
}

TEST(WebVttSpecLayoutTest, PercentageLineMatrixMatchesTheSpecAlgorithm) {
  Lcg random(11U);
  for (int scenario = 0; scenario < 300; ++scenario) {
    std::vector<CaptionCueLayout> cues;
    const std::uint32_t count = 1 + random.Next(4);
    cues.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
      cues.push_back(RandomCue(random, false));
    }
    ExpectMatchesSpec(cues);
  }
}

TEST(WebVttSpecLayoutTest, MixedMatrixMatchesTheSpecAlgorithm) {
  Lcg random(23U);
  for (int scenario = 0; scenario < 300; ++scenario) {
    std::vector<CaptionCueLayout> cues;
    const std::uint32_t count = 2 + random.Next(4);
    cues.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
      cues.push_back(RandomCue(random, random.Next(2) == 0));
    }
    ExpectMatchesSpec(cues);
  }
}

}
}
