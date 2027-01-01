#include "lux/desktop_ui/chapter_gaps.h"

#include <algorithm>
#include <span>
#include <string_view>
#include <vector>

#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

float PlaceOf(const ChapterLine& line, umbra::ui::Micros time) {
  const auto length = static_cast<double>(line.window_end - line.window_start);
  const double fraction =
      length <= 0 ? 0 : static_cast<double>(time - line.window_start) / length;
  const float along = line.width * static_cast<float>(fraction);
  return line.rtl ? line.x + line.width - along : line.x + along;
}

bool TooNear(const LineSpan& gap, std::span<const LineSpan> clear) {
  return std::ranges::any_of(clear, [&gap](const LineSpan& space) {
    return gap.start < space.end + kChapterAdClearance &&
           gap.end > space.start - kChapterAdClearance;
  });
}

}

float ChapterGapWidth(float rest_height, float scale) {
  return (rest_height <= kThinLineLimit ? kThinChapterGap : kChapterGap) *
         scale;
}

bool ChaptersDrawn(const umbra::ui::ViewModel& view_model,
                   float viewport_width) {
  return view_model.progress.segments ==
             umbra::ui::ProgressSegments::kChapters &&
         !view_model.seek_bar.live && !view_model.modes.ad_active &&
         !view_model.seek_bar.ad.has_value() &&
         viewport_width >= kChapterMinimumWidth;
}

std::vector<LineSpan> ChapterGaps(const ChapterLine& line,
                                  std::span<const umbra::ui::Chapter> chapters,
                                  std::span<const LineSpan> clear) {
  std::vector<umbra::ui::Micros> edges;
  for (const umbra::ui::Chapter& chapter : chapters) {
    edges.push_back(chapter.start_us);
    edges.push_back(chapter.end_us);
  }
  std::ranges::sort(edges);
  const auto repeated = std::ranges::unique(edges);
  edges.erase(repeated.begin(), repeated.end());
  std::vector<LineSpan> gaps;
  for (const umbra::ui::Micros edge : edges) {
    if (edge <= line.window_start || edge >= line.window_end) {
      continue;
    }
    const float centre = PlaceOf(line, edge);
    const LineSpan gap{.start = centre - (line.gap / 2),
                       .end = centre + (line.gap / 2)};
    if (!TooNear(gap, clear)) {
      gaps.push_back(gap);
    }
  }
  std::ranges::sort(gaps, {}, &LineSpan::start);
  return gaps;
}

std::vector<LineSpan> LinePieces(float x, float width,
                                 std::span<const LineSpan> gaps) {
  std::vector<LineSpan> pieces;
  float from = x;
  for (const LineSpan& gap : gaps) {
    if (gap.start > from) {
      pieces.push_back(
          LineSpan{.start = from, .end = std::min(gap.start, x + width)});
    }
    from = std::max(from, gap.end);
  }
  if (from < x + width) {
    pieces.push_back(LineSpan{.start = from, .end = x + width});
  }
  return pieces;
}

std::string_view ChapterTitleAt(std::span<const umbra::ui::Chapter> chapters,
                                umbra::ui::Micros position) {
  for (const umbra::ui::Chapter& chapter : chapters) {
    if (position >= chapter.start_us && position < chapter.end_us) {
      return chapter.title;
    }
  }
  return {};
}

}
