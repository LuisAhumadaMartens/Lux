#ifndef LUX_DESKTOP_UI_CHAPTER_GAPS_H_
#define LUX_DESKTOP_UI_CHAPTER_GAPS_H_

#include <span>
#include <string_view>
#include <vector>

#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

inline constexpr float kThinChapterGap = 3.0F;
inline constexpr float kChapterGap = 4.0F;
inline constexpr float kThinLineLimit = 5.0F;
inline constexpr float kChapterAdClearance = 16.0F;
inline constexpr float kChapterTitleWidth = 148.0F;
inline constexpr float kChapterMinimumWidth = 240.0F;

struct LineSpan {
  float start = 0;
  float end = 0;

  friend bool operator==(const LineSpan&, const LineSpan&) = default;
};

struct ChapterLine {
  float x = 0;
  float width = 0;
  bool rtl = false;
  umbra::ui::Micros window_start = 0;
  umbra::ui::Micros window_end = 0;
  float gap = kChapterGap;
};

[[nodiscard]] float ChapterGapWidth(float rest_height, float scale);
[[nodiscard]] bool ChaptersDrawn(const umbra::ui::ViewModel& view_model,
                                 float viewport_width);
[[nodiscard]] std::vector<LineSpan> ChapterGaps(
    const ChapterLine& line, std::span<const umbra::ui::Chapter> chapters,
    std::span<const LineSpan> clear);
[[nodiscard]] std::vector<LineSpan> LinePieces(float x, float width,
                                               std::span<const LineSpan> gaps);
[[nodiscard]] std::string_view ChapterTitleAt(
    std::span<const umbra::ui::Chapter> chapters, umbra::ui::Micros position);

}

#endif
