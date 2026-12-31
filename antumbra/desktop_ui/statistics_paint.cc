#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <vector>

#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/statistics_style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "umbra/ui/statistics.h"

namespace lux::desktop_ui {
namespace {

constexpr int kShadowSteps = 6;
constexpr float kMicrosPerSecond = 1'000'000;

Rgba Faded(Rgba colour, float alpha) {
  colour.alpha *= alpha;
  return colour;
}

void PaintText(DrawList& list, const StatisticsText& text, const Rgba& colour) {
  const GlyphStyle style{.bold = text.bold, .italic = false, .sideways = false};
  float x = text.origin.x;
  for (const ShapedGlyph& glyph : text.shaped.glyphs) {
    list.DrawGlyph(glyph.glyph,
                   Point{x + (glyph.x_offset * text.font_size),
                         text.origin.y - (glyph.y_offset * text.font_size)},
                   text.font_size, Faded(colour, text.alpha), glyph.face_id,
                   style);
    x += glyph.x_advance * text.font_size;
  }
}

void PaintTextShadow(DrawList& list, const StatisticsText& text) {
  float x = text.origin.x;
  for (const ShapedGlyph& glyph : text.shaped.glyphs) {
    list.DrawGlyphShadow(glyph.glyph,
                         Point{x, text.origin.y + kStatisticsSwipeShadowOffset},
                         text.font_size, Rgba{0, 0, 0, 0.7F}, glyph.face_id,
                         kStatisticsSwipeShadowSigma);
    x += glyph.x_advance * text.font_size;
  }
}

float Progress(const StatisticsPaint& paint, std::int64_t since,
               float duration) {
  return std::clamp(static_cast<float>(paint.now_us - since) / duration, 0.0F,
                    1.0F);
}

float Shake(float progress) {
  if (progress < 0.25F) {
    return -kStatisticsShake * (progress / 0.25F);
  }
  if (progress < 0.75F) {
    return -kStatisticsShake +
           (2 * kStatisticsShake * ((progress - 0.25F) / 0.5F));
  }
  return kStatisticsShake * ((1 - progress) / 0.25F);
}

float Lift(float progress) {
  return progress < 0.4F ? progress / 0.4F : (1 - progress) / 0.6F;
}

void PaintShade(DrawList& list, const Rect& area) {
  list.FillRoundedRect(area, 0, kStatisticsShadeOuter);
  const float outer = kStatisticsShadeOuter.alpha;
  const float added = (kStatisticsShadeInner.alpha - outer) / (1 - outer);
  Rgba step = kStatisticsShadeOuter;
  step.alpha =
      1 - std::pow(1 - added, 1.0F / static_cast<float>(kStatisticsShadeSteps));
  const float diameter = std::min(area.width, area.height);
  const Point centre = area.Centre();
  for (int ring = kStatisticsShadeSteps; ring > 0; --ring) {
    const float side = diameter * static_cast<float>(ring) /
                       static_cast<float>(kStatisticsShadeSteps);
    list.FillRoundedRect(
        {centre.x - (side / 2), centre.y - (side / 2), side, side}, side / 2,
        step);
  }
}

void PaintSquare(DrawList& list, const StatisticsSquare& square, float radius,
                 umbra::ui::StatisticsCodeResult result) {
  const bool wrong = result == umbra::ui::StatisticsCodeResult::kWrong;
  Rgba edge = square.entered ? kStatisticsInk : kStatisticsEdge;
  if (wrong) {
    edge = kStatisticsWrong;
  }
  list.FillAndStrokeRoundedRect(
      square.box, radius,
      square.entered ? kStatisticsInk : kStatisticsSquareFill,
      kStatisticsSquareBorder, edge);
  list.DrawIcon(square.icon, square.arrow,
                square.entered ? kStatisticsMarkInk : kStatisticsHint);
}

void PaintSegment(DrawList& list, Point from, Point to, const Rgba& colour) {
  const float dx = to.x - from.x;
  const float dy = to.y - from.y;
  const float length = std::hypot(dx, dy);
  if (length <= 0) {
    return;
  }
  const float cosine = dx / length;
  const float sine = dy / length;
  list.PushMotion(Affine{.a = cosine,
                         .b = sine,
                         .c = -sine,
                         .d = cosine,
                         .e = from.x,
                         .f = from.y},
                  1.0F);
  constexpr float kHalf = kStatisticsPlotLine / 2;
  list.FillRoundedRect({-kHalf, -kHalf, length + (2 * kHalf), 2 * kHalf}, kHalf,
                       colour);
  list.PopMotion();
}

float CornerBase(const Rect& plot, float x) {
  const float edge = std::min(x - plot.x, plot.Right() - x);
  if (edge >= kStatisticsPlotRadius) {
    return plot.Bottom();
  }
  const float inward = kStatisticsPlotRadius - std::max(edge, 0.0F);
  return plot.Bottom() - kStatisticsPlotRadius +
         std::sqrt((kStatisticsPlotRadius * kStatisticsPlotRadius) -
                   (inward * inward));
}

void PaintArea(DrawList& list, const std::vector<Point>& points,
               const Rect& plot, float shift, const Rgba& colour) {
  std::size_t segment = 0;
  if (points.size() < 2) {
    return;
  }
  const float last = points.back().x - shift;
  const float first = std::floor(points.front().x - shift);
  const int columns = static_cast<int>(std::ceil(last - first));
  for (int step = 0; step < columns; ++step) {
    const float column = first + static_cast<float>(step);
    const float middle = column + 0.5F + shift;
    while (segment + 2 < points.size() && points[segment + 1].x <= middle) {
      ++segment;
    }
    const Point from = points[segment];
    const Point to = points[segment + 1];
    const float share =
        to.x > from.x
            ? std::clamp((middle - from.x) / (to.x - from.x), 0.0F, 1.0F)
            : 1.0F;
    const float top = from.y + ((to.y - from.y) * share);
    const float base = CornerBase(plot, column + 0.5F);
    if (base > top) {
      list.FillRoundedRect({column, top, 1, base - top}, 0, colour);
    }
  }
}

float HeightAt(const std::vector<Point>& points, float x) {
  const auto after =
      std::ranges::lower_bound(points, x, {}, [](Point p) { return p.x; });
  if (after == points.begin()) {
    return points.front().y;
  }
  if (after == points.end()) {
    return points.back().y;
  }
  const Point from = *std::prev(after);
  return from.y + ((after->y - from.y) * (x - from.x) / (after->x - from.x));
}

void PaintLevelRun(DrawList& list, Point from, Point to, const Rgba& colour) {
  const float width = to.x - from.x;
  const float slope = (to.y - from.y) / width;
  const float half = kStatisticsPlotLine / 2 * std::hypot(1.0F, slope);
  list.PushMotion(
      Affine{.a = 1, .b = slope, .c = 0, .d = 1, .e = from.x, .f = from.y},
      1.0F);
  list.FillRoundedRect({0, -half, width, 2 * half}, 0, colour);
  list.PopMotion();
}

void PaintLine(DrawList& list, const std::vector<Point>& points, float shift,
               const Rgba& colour) {
  for (std::size_t index = 1; index < points.size(); ++index) {
    const Point from = points[index - 1];
    const Point to = points[index];
    if (std::abs(to.y - from.y) > to.x - from.x) {
      PaintSegment(list, {from.x - shift, from.y}, {to.x - shift, to.y},
                   colour);
      continue;
    }
    const float start = std::round(from.x - shift);
    const float end = std::round(to.x - shift);
    if (end > start) {
      PaintLevelRun(list, {start, HeightAt(points, start + shift)},
                    {end, HeightAt(points, end + shift)}, colour);
    }
  }
}

void PaintGraph(DrawList& list, const StatisticsGraph& graph, float shift) {
  const Rect& plot = graph.plot;
  list.FillRoundedRect(plot, kStatisticsPlotRadius,
                       Faded(kStatisticsInk, kStatisticsPlotFill));
  const float inset = kStatisticsPlotRadius / 2;
  list.FillRoundedRect(
      {plot.x + inset, plot.Bottom() - 1, plot.width - (2 * inset), 1}, 0,
      Faded(kStatisticsInk, kStatisticsPlotBase));
  list.PushClip(plot);
  for (const Rect& stall : graph.stalls) {
    list.FillRoundedRect(stall.Translated({-shift, 0}), 0,
                         Faded(kStatisticsStall, kStatisticsStallAlpha));
  }
  for (const Rect& bar : graph.bars) {
    list.FillRoundedRect(bar.Translated({-shift, 0}), 0,
                         Faded(kStatisticsInk, kStatisticsLineAlpha));
  }
  for (const std::vector<Point>& area : graph.areas) {
    PaintArea(list, area, plot, shift, Faded(kStatisticsInk, graph.area_alpha));
  }
  for (const std::vector<Point>& line : graph.lines) {
    PaintLine(list, line, shift, Faded(kStatisticsInk, kStatisticsLineAlpha));
  }
  list.PopClip();
}

void PaintGraphs(DrawList& list, const StatisticsGraphs& graphs, float shift) {
  for (const StatisticsGraph& graph : graphs.graphs) {
    PaintGraph(list, graph, shift);
  }
  for (const StatisticsMark& mark : graphs.marks) {
    Rgba colour = Faded(kStatisticsInk, kStatisticsLineAlpha);
    if (mark.kind == StatisticsMarkKind::kAreaKey) {
      colour = Faded(kStatisticsInk, kStatisticsKeyAreaAlpha);
    } else if (mark.kind == StatisticsMarkKind::kStallKey) {
      colour = kStatisticsStall;
    }
    list.FillRoundedRect(mark.box, kStatisticsMarkRadius, colour);
  }
  if (!graphs.reading_x.has_value()) {
    return;
  }
  for (const StatisticsGraph& graph : graphs.graphs) {
    list.FillRoundedRect(
        {*graphs.reading_x - (kStatisticsReadingWidth / 2), graph.plot.y,
         kStatisticsReadingWidth, graph.plot.height},
        0, Faded(kStatisticsInk, kStatisticsReadingAlpha));
  }
}

void PaintFadeOut(DrawList& list, const Rect& panel, const Rgba& fill) {
  constexpr float kHeight = 34;
  constexpr float kStep = 2;
  for (int band = 0; band < static_cast<int>(kHeight / kStep); ++band) {
    const float offset = static_cast<float>(band) * kStep;
    list.FillRoundedRect(
        {panel.x, panel.Bottom() - kHeight + offset, panel.width, kStep}, 0,
        Faded(fill, (offset + (kStep / 2)) / kHeight));
  }
}

}

void PaintStatisticsCode(DrawList& list, const StatisticsCodeLayout& code,
                         const StatisticsPaint& paint) {
  using umbra::ui::StatisticsCodeResult;
  PaintShade(list, code.area);
  float shake = 0;
  if (!paint.reduced_motion && code.result == StatisticsCodeResult::kWrong) {
    shake = Shake(Progress(paint, code.changed_us, kStatisticsShakeUs));
  }
  for (const StatisticsSquare& square : code.squares) {
    Affine motion = Affine::Translation(shake, 0);
    float glow = 0;
    if (!paint.reduced_motion &&
        code.result == StatisticsCodeResult::kAccepted) {
      glow = Lift(Progress(paint, code.changed_us, kStatisticsWinUs));
      motion = Affine::Translation(0, kStatisticsWinLift * glow);
    } else if (!paint.reduced_motion && square.last) {
      const float scale = kStatisticsPopScale +
                          ((1 - kStatisticsPopScale) *
                           Progress(paint, code.changed_us, kStatisticsPopUs));
      const Point centre = square.box.Centre();
      motion = Affine{.a = scale,
                      .b = 0,
                      .c = 0,
                      .d = scale,
                      .e = shake + (centre.x * (1 - scale)),
                      .f = centre.y * (1 - scale)};
    }
    list.PushMotion(motion, 1.0F);
    if (glow > 0) {
      for (int step = kShadowSteps; step > 0; --step) {
        const float reach = kStatisticsWinGlow * static_cast<float>(step) /
                            static_cast<float>(kShadowSteps);
        list.FillRoundedRect(square.box.Inflated(reach), code.radius + reach,
                             Faded(kStatisticsInk, 0.7F * glow / 12));
      }
    }
    PaintSquare(list, square, code.radius, code.result);
    list.PopMotion();
  }
  if (code.swipe.has_value()) {
    PaintTextShadow(list, *code.swipe);
    PaintText(list, *code.swipe, kStatisticsInk);
  }
}

void PaintStatisticsPanel(DrawList& list, const StatisticsPanelLayout& panel,
                          const StatisticsPaint& paint) {
  const Rgba fill = panel.small ? kStatisticsFillSmall : kStatisticsFill;
  list.FillRoundedRect(panel.panel, panel.radius, fill);
  list.PushClip(panel.panel);
  for (const StatisticsText& text : panel.rows) {
    PaintText(list, text, kStatisticsInk);
  }
  for (const StatisticsText& text : panel.labels) {
    PaintText(list, text, kStatisticsInk);
  }
  if (panel.graphs.has_value()) {
    const float elapsed =
        paint.reduced_motion
            ? 0.0F
            : std::clamp(static_cast<float>(paint.now_us - paint.readings_us) /
                             kMicrosPerSecond,
                         0.0F, 1.0F);
    PaintGraphs(list, *panel.graphs, elapsed * panel.graphs->second_width);
  }
  if (panel.content_height - panel.scroll - panel.panel.height > 6) {
    PaintFadeOut(list, panel.panel, fill);
  }
  list.PopClip();
  list.DrawIcon(panel.close.icon, IconId::kClose, kStatisticsInk);
  if (panel.copy.has_value()) {
    list.DrawIcon(panel.copy->icon,
                  panel.copied ? IconId::kCheck : IconId::kCopy,
                  panel.copied ? kStatisticsCopied : kStatisticsInk);
  }
}

}
