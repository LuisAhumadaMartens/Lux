#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/compact_player.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/statistics_style.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

constexpr double kRightEdge = kStatisticsWindowSeconds + 1;
constexpr double kBitsPerMegabit = 1e6;

IconId ArrowOf(umbra::ui::Direction direction) {
  switch (direction) {
    case umbra::ui::Direction::kUp:
      return IconId::kArrowUp;
    case umbra::ui::Direction::kRight:
      return IconId::kArrowRight;
    case umbra::ui::Direction::kDown:
      return IconId::kArrowDown;
    case umbra::ui::Direction::kLeft:
      return IconId::kArrowLeft;
  }
  return IconId::kArrowUp;
}

class Writer {
 public:
  explicit Writer(const StatisticsInput& input) : input_(&input) {}

  [[nodiscard]] StatisticsText Make(std::string text, float font,
                                    float alpha = 1) const {
    StatisticsText made;
    made.shaped = input_->shaper->Shape(text, input_->catalogue->Direction());
    made.text = std::move(text);
    made.font_size = font;
    made.alpha = alpha;
    return made;
  }

  [[nodiscard]] StatisticsText Value(std::string text, float font) const {
    StatisticsText made = Make(std::move(text), font);
    made.bold = true;
    return made;
  }

  [[nodiscard]] static float Width(const StatisticsText& text) {
    return text.shaped.advance * text.font_size;
  }

  [[nodiscard]] float Baseline(float font, float top, float height) const {
    const FontMetrics metrics = input_->shaper->Metrics();
    const float line = (metrics.ascent + metrics.descent) * font;
    return top + ((height - line) / 2) + (metrics.ascent * font);
  }

  [[nodiscard]] std::vector<std::string> Wrap(const std::string& text,
                                              float font, float width) const {
    return WrapText(*input_->shaper, input_->catalogue->Direction(), text, font,
                    width);
  }

  [[nodiscard]] std::string Resolve(
      std::string_view key,
      const std::vector<umbra::ui::TextArg>& args = {}) const {
    return input_->catalogue->Resolve(key, args);
  }

 private:
  const StatisticsInput* input_;
};

struct PanelShape {
  StatisticsMetrics metrics;
  bool small = false;
  bool narrow_rows = false;
  bool rtl = false;
  bool slim = false;
  bool portrait = false;
  bool compact = false;
  bool tv = false;
  StatisticsSurface surface = StatisticsSurface::kBox;
};

void Pad(StatisticsMetrics& metrics, const StatisticsPadding& padding) {
  metrics.pad_top = padding.top;
  metrics.pad_end = padding.end;
  metrics.pad_bottom = padding.bottom;
  metrics.pad_start = padding.start;
}

void PadSurface(PanelShape& shape) {
  switch (shape.surface) {
    case StatisticsSurface::kBox:
      return;
    case StatisticsSurface::kGlass:
      if (shape.portrait) {
        Pad(shape.metrics, kStatisticsGlassPortrait);
      } else {
        Pad(shape.metrics,
            shape.compact ? kStatisticsGlassCompact : kStatisticsGlassWide);
      }
      return;
    case StatisticsSurface::kCorner:
      if (shape.portrait) {
        Pad(shape.metrics, kStatisticsCornerPortrait);
      } else if (!shape.compact) {
        Pad(shape.metrics, kStatisticsCornerWide);
      }
      return;
    case StatisticsSurface::kBare:
      float end = kStatisticsBareEnd;
      if (!shape.compact) {
        end += kStatisticsBareReach;
      }
      Pad(shape.metrics,
          {.top = kStatisticsBareLift, .end = end, .bottom = 0, .start = 0});
      return;
  }
}

std::optional<PanelShape> ShapeOf(const StatisticsInput& input) {
  const auto [width, height] = input.viewport;
  PanelShape shape{.metrics = kStatisticsWide};
  shape.portrait = height > width;
  shape.small = !shape.portrait && width < kSmallPlayerWidth;
  shape.compact =
      !shape.small && !shape.portrait && width < kCompactPlayerWidth;
  shape.tv = input.view_model->modes.layout == umbra::ui::Layout::kTv;
  const bool menu = input.view_model->menu.open;
  if (menu && (width < kCompactPlayerWidth || height > width)) {
    return std::nullopt;
  }
  shape.slim = menu;
  if (shape.small) {
    shape.metrics = kStatisticsSmall;
    if (input.view_model->modes.compact_statistics) {
      shape.metrics.font = 12;
      shape.narrow_rows = IsNarrowLandscape(input.viewport);
      if (shape.narrow_rows) {
        shape.rtl = input.view_model->modes.rtl;
        shape.metrics.term = 86;
        shape.metrics.term_gap = 8;
        Pad(shape.metrics, {.top = 10, .end = 12, .bottom = 10, .start = 12});
      }
    }
  } else if (shape.portrait) {
    shape.metrics = kStatisticsPortrait;
  } else if (shape.compact) {
    shape.metrics = kStatisticsCompact;
    if (input.touch) {
      shape.metrics.line_height = 1.16F;
      shape.metrics.group_gap = 2;
    }
  } else if (shape.tv && input.surface != StatisticsSurface::kCorner) {
    shape.metrics.font = kStatisticsTvFont;
  }
  if (width < kSmallPlayerWidth) {
    shape.metrics.font = kStatisticsWide.font;
  }
  if (!shape.small) {
    shape.surface = input.surface;
    PadSurface(shape);
  }
  return shape;
}

float ListHeight(const Writer& writer, const PanelShape& shape,
                 const StatisticsGroups& groups, float value_width,
                 Point origin, std::vector<StatisticsText>* out) {
  const StatisticsMetrics& metrics = shape.metrics;
  const float line = metrics.font * metrics.line_height;
  float y = origin.y;
  const float total_width = metrics.term + metrics.term_gap + value_width;
  const auto start = [&](const StatisticsText& text, float offset) {
    return origin.x +
           (shape.rtl ? total_width - offset - Writer::Width(text) : offset);
  };
  bool first_group = true;
  std::size_t row_number = 0;
  for (const auto& group : groups) {
    if (group.empty()) {
      continue;
    }
    y += first_group ? 0 : metrics.group_gap;
    first_group = false;
    bool first_row = true;
    for (const StatisticsRow& row : group) {
      y += first_row ? 0 : metrics.row_gap;
      first_row = false;
      const auto terms = writer.Wrap(row.label, metrics.font, metrics.term);
      const float action_room = shape.narrow_rows && row_number < 3 ? 28 : 0;
      ++row_number;
      const auto values = writer.Wrap(
          row.value, metrics.font, std::max(1.0F, value_width - action_room));
      for (std::size_t index = 0; index < terms.size(); ++index) {
        StatisticsText text =
            writer.Make(terms[index], metrics.font, kStatisticsTermAlpha);
        text.origin = {
            start(text, 0),
            writer.Baseline(metrics.font,
                            y + (static_cast<float>(index) * line), line)};
        out->push_back(std::move(text));
      }
      for (std::size_t index = 0; index < values.size(); ++index) {
        StatisticsText text = writer.Make(values[index], metrics.font);
        text.origin = {
            start(text, metrics.term + metrics.term_gap),
            writer.Baseline(metrics.font,
                            y + (static_cast<float>(index) * line), line)};
        out->push_back(std::move(text));
      }
      y += line * static_cast<float>(
                      std::max<std::size_t>({terms.size(), values.size(), 1}));
    }
  }
  return y - origin.y;
}

struct Sample {
  double x = 0;
  double value = 0;
};
using Run = std::vector<Sample>;

template <typename Read>
std::vector<Run> Segments(const std::vector<StatisticsPoint>& ordered,
                          Read read) {
  std::vector<Run> found;
  Run run;
  for (const StatisticsPoint& point : ordered) {
    const std::optional<double> value = read(point);
    if (value.has_value() && std::isfinite(*value)) {
      run.push_back({kRightEdge - point.age_s, *value});
    } else if (!run.empty()) {
      found.push_back(std::move(run));
      run = {};
    }
  }
  if (!run.empty()) {
    run.push_back({kRightEdge + 1, run.back().value});
    found.push_back(std::move(run));
  }
  return found;
}

template <typename Read>
double Largest(const std::vector<StatisticsPoint>& points, double floor,
               Read read) {
  double top = floor;
  for (const StatisticsPoint& point : points) {
    const std::optional<double> value = read(point);
    if (value.has_value() && std::isfinite(*value)) {
      top = std::max(top, *value * 1.1);
    }
  }
  return top;
}

std::optional<double> Megabits(std::optional<double> bits) {
  return bits.has_value() ? std::optional(*bits / kBitsPerMegabit)
                          : std::nullopt;
}

struct PlotScale {
  Rect plot;
  double top = 1;

  [[nodiscard]] float X(double x) const {
    return plot.x +
           (static_cast<float>(x / kStatisticsWindowSeconds) * plot.width);
  }
  [[nodiscard]] float Y(double value) const {
    const double share = std::clamp(value / top, 0.0, 1.0);
    return plot.Bottom() -
           (static_cast<float>(share) * plot.height * kStatisticsPlotRise);
  }
  [[nodiscard]] std::vector<Point> Line(const Run& run) const {
    std::vector<Point> points;
    points.reserve(run.size());
    for (const Sample& sample : run) {
      points.emplace_back(X(sample.x), Y(sample.value));
    }
    return points;
  }
  [[nodiscard]] std::vector<Point> Steps(const Run& run) const {
    std::vector<Point> points;
    points.reserve(run.size() * 2);
    for (const Sample& sample : run) {
      if (!points.empty()) {
        points.emplace_back(X(sample.x), points.back().y);
      }
      points.emplace_back(X(sample.x), Y(sample.value));
    }
    return points;
  }
};

void FillGraphs(StatisticsGraphs& graphs, const StatisticsReadings& readings) {
  std::vector<StatisticsPoint> ordered = readings.points;
  std::ranges::stable_sort(
      ordered, [](const StatisticsPoint& first, const StatisticsPoint& second) {
        return first.age_s > second.age_s;
      });
  const auto buffer = [](const StatisticsPoint& point) {
    return point.buffer_s;
  };
  const auto network = [](const StatisticsPoint& point) {
    return Megabits(point.bandwidth_bps);
  };
  const auto quality = [](const StatisticsPoint& point) {
    return Megabits(point.quality_bps);
  };
  const auto latency = [](const StatisticsPoint& point) {
    return point.latency_s;
  };

  auto& [first, second, third] = graphs.graphs;
  const PlotScale held{.plot = first.plot, .top = Largest(ordered, 34, buffer)};
  for (const Run& run : Segments(ordered, buffer)) {
    first.areas.push_back(held.Line(run));
    first.lines.push_back(held.Line(run));
  }
  first.area_alpha = kStatisticsAreaAlpha;
  for (const StatisticsPoint& point : ordered) {
    if (point.stalled) {
      const float x = held.X(kRightEdge - point.age_s - 1);
      first.stalls.emplace_back(x, first.plot.y,
                                held.X(kRightEdge - point.age_s) - x,
                                first.plot.height);
    }
  }

  const PlotScale flow{.plot = second.plot,
                       .top = std::max(Largest(ordered, 20, network),
                                       Largest(ordered, 20, quality))};
  for (const Run& run : Segments(ordered, quality)) {
    second.areas.push_back(flow.Steps(run));
  }
  for (const Run& run : Segments(ordered, network)) {
    second.lines.push_back(flow.Line(run));
  }
  second.area_alpha = kStatisticsQualityAlpha;

  if (readings.live) {
    const PlotScale delay{.plot = third.plot,
                          .top = Largest(ordered, 10, latency)};
    for (const Run& run : Segments(ordered, latency)) {
      third.lines.push_back(delay.Line(run));
    }
    return;
  }
  double most = 4;
  for (const StatisticsPoint& point : ordered) {
    most = std::max(most, point.dropped.value_or(0));
  }
  const PlotScale frames{.plot = third.plot, .top = most};
  for (const StatisticsPoint& point : ordered) {
    if (point.dropped.value_or(0) > 0) {
      const float x = frames.X(kRightEdge - point.age_s - 0.85);
      const float y = frames.Y(point.dropped.value_or(0));
      third.bars.emplace_back(x, y,
                              frames.X(kRightEdge - point.age_s - 0.15) - x,
                              third.plot.Bottom() - y);
    }
  }
}

class GraphsBuilder {
 public:
  GraphsBuilder(const StatisticsInput& input, const Writer& writer,
                const PanelShape& shape, StatisticsPanelLayout& panel)
      : input_(&input),
        writer_(&writer),
        metrics_(shape.metrics),
        compact_(shape.compact),
        panel_(&panel) {}

  float Place(Point origin, float width) {
    const StatisticsReadings& readings = *input_->readings;
    StatisticsGraphs graphs;
    graphs.radius = kStatisticsPlotRadius;
    if (panel_->surface == StatisticsSurface::kGlass) {
      graphs.radius = kStatisticsPlotRadiusGlass;
    } else if (panel_->surface == StatisticsSurface::kCorner) {
      graphs.radius = kStatisticsPlotRadiusCorner;
    }
    graphs.filled = panel_->surface != StatisticsSurface::kBare;
    const StatisticsPoint* point =
        StatisticsPointAt(readings.points, input_->seconds_back);
    const float label_height = metrics_.label_font * metrics_.line_height;
    float y = origin.y;
    for (std::size_t index = 0; index < graphs.graphs.size(); ++index) {
      y += index == 0 ? 0 : metrics_.graph_gap;
      baseline_ = writer_->Baseline(metrics_.label_font, y, label_height);
      middle_ = y + (label_height / 2);
      x_ = origin.x;
      right_ = origin.x + width;
      Label(graphs, index, point);
      y += label_height + kStatisticsLabelBelow;
      graphs.graphs.at(index).plot =
          Rect{origin.x, y, width, metrics_.plot_height};
      y += metrics_.plot_height;
    }
    const float axis_height = kStatisticsAxisFont * metrics_.line_height;
    y += metrics_.graph_gap - kStatisticsAxisLift;
    Axis(origin, width, writer_->Baseline(kStatisticsAxisFont, y, axis_height));
    y += axis_height;
    graphs.area = Rect{origin.x, origin.y, width, y - origin.y};
    graphs.second_width = width / static_cast<float>(kStatisticsWindowSeconds);
    if (input_->seconds_back.has_value()) {
      graphs.reading_x =
          origin.x + (width * static_cast<float>((kStatisticsWindowSeconds -
                                                  *input_->seconds_back) /
                                                 kStatisticsWindowSeconds));
    }
    FillGraphs(graphs, readings);
    panel_->graphs = std::move(graphs);
    return y - origin.y;
  }

 private:
  void Put(std::string text, float alpha) {
    StatisticsText made =
        alpha == 1 ? writer_->Value(std::move(text), metrics_.label_font)
                   : writer_->Make(std::move(text), metrics_.label_font, alpha);
    made.origin = {x_, baseline_};
    x_ += Writer::Width(made) + metrics_.label_gap;
    panel_->labels.push_back(std::move(made));
  }

  void Mark(StatisticsGraphs& graphs, StatisticsMarkKind kind, float width,
            float height) {
    graphs.marks.push_back(
        {.box = {x_, middle_ - (height / 2), width, height}, .kind = kind});
    x_ += width + metrics_.label_gap;
  }

  void Label(StatisticsGraphs& graphs, std::size_t index,
             const StatisticsPoint* point) {
    const auto one = [](std::optional<double> value, std::string_view unit) {
      if (!value.has_value()) {
        return std::string("–");
      }
      return absl::StrCat(StatisticsDecimal(*value), unit);
    };
    if (index == 0) {
      Put(writer_->Resolve("statistics.buffer"), kStatisticsNameAlpha);
      Put(one(point == nullptr ? std::nullopt : point->buffer_s, " s"), 1);
      if (std::ranges::any_of(input_->readings->points,
                              &StatisticsPoint::stalled)) {
        const std::string stall = writer_->Resolve("statistics.stall");
        const float width =
            Writer::Width(writer_->Make(stall, metrics_.label_font));
        x_ = std::max(
            x_, right_ - width - kStatisticsStallWidth - metrics_.label_gap);
        Mark(graphs, StatisticsMarkKind::kStallKey, kStatisticsStallWidth,
             kStatisticsStallHeight);
        Put(stall, 1);
      }
      return;
    }
    if (index == 1) {
      Mark(graphs, StatisticsMarkKind::kLineKey, kStatisticsMarkWidth,
           kStatisticsMarkLine);
      Put(writer_->Resolve("statistics.network"), kStatisticsNameAlpha);
      Put(one(point == nullptr ? std::nullopt : Megabits(point->bandwidth_bps),
              ""),
          1);
      const std::string name = writer_->Resolve("statistics.quality");
      const std::string value = one(
          point == nullptr ? std::nullopt : Megabits(point->quality_bps), "");
      const std::string unit = compact_ ? "" : " Mbit/s";
      const float needed =
          kStatisticsMarkWidth + (2 * metrics_.label_gap) +
          Writer::Width(writer_->Make(name, metrics_.label_font)) +
          Writer::Width(writer_->Make(value + unit, metrics_.label_font));
      x_ = std::max(x_, right_ - needed);
      Mark(graphs, StatisticsMarkKind::kAreaKey, kStatisticsMarkWidth,
           kStatisticsMarkArea);
      Put(name, kStatisticsNameAlpha);
      Put(value + unit, 1);
      return;
    }
    if (input_->readings->live) {
      Put(writer_->Resolve("statistics.live_delay"), kStatisticsNameAlpha);
      Put(one(point == nullptr ? std::nullopt : point->latency_s, " s"), 1);
      return;
    }
    Put(writer_->Resolve("statistics.dropped_frames"), kStatisticsNameAlpha);
    Put(point == nullptr || !point->dropped.has_value()
            ? std::string("–")
            : absl::StrCat(*point->dropped, "/s"),
        1);
  }

  void Axis(Point origin, float width, float baseline) {
    const auto put = [this, baseline](StatisticsText text, float x) {
      text.origin = {x, baseline};
      panel_->labels.push_back(std::move(text));
    };
    put(writer_->Make("-60 s", kStatisticsAxisFont, kStatisticsAxisAlpha),
        origin.x);
    const std::string now = writer_->Resolve("statistics.now");
    StatisticsText end =
        writer_->Make(now, kStatisticsAxisFont, kStatisticsAxisAlpha);
    const float end_width = Writer::Width(end);
    put(std::move(end), origin.x + width - end_width);
    if (input_->seconds_back.has_value()) {
      StatisticsText reading =
          writer_->Make(*input_->seconds_back > 0
                            ? absl::StrCat("-", *input_->seconds_back, " s")
                            : now,
                        kStatisticsAxisFont, kStatisticsAxisAlpha);
      const float reading_width = Writer::Width(reading);
      put(std::move(reading), origin.x + ((width - reading_width) / 2));
    }
  }

  const StatisticsInput* input_;
  const Writer* writer_;
  StatisticsMetrics metrics_;
  bool compact_;
  StatisticsPanelLayout* panel_;
  float baseline_ = 0;
  float middle_ = 0;
  float x_ = 0;
  float right_ = 0;
};

StatisticsButton ButtonAt(const Rect& panel, float end, float top, bool rtl) {
  const Rect box{rtl ? panel.x + end : panel.Right() - end - kStatisticsAction,
                 panel.y + top, kStatisticsAction, kStatisticsAction};
  const float inset = (kStatisticsAction - kStatisticsActionIcon) / 2;
  return {.box = box,
          .icon = {box.x + inset, box.y + inset, kStatisticsActionIcon,
                   kStatisticsActionIcon},
          .hit = box.Inflated(kStatisticsActionReach)};
}

struct PanelPlace {
  Point corner;
  float room = 0;
  float radius = 0;
};

PanelPlace Placed(const PanelShape& shape, float width) {
  const float inset = shape.compact || shape.portrait ? kStatisticsInsetCompact
                                                      : kStatisticsInset;
  if (shape.small) {
    return {.corner = {0, 0}, .room = width, .radius = 0};
  }
  PanelPlace place{.corner = {inset, inset},
                   .room = width - (2 * inset),
                   .radius = kStatisticsRadius};
  switch (shape.surface) {
    case StatisticsSurface::kBox:
      break;
    case StatisticsSurface::kGlass:
      place.radius = kStatisticsRadiusGlass;
      break;
    case StatisticsSurface::kCorner:
      place.corner = {0, 0};
      place.radius = shape.compact ? kStatisticsRadiusCornerCompact
                                   : kStatisticsRadiusCorner;
      if (shape.portrait) {
        place.room = width;
      }
      break;
    case StatisticsSurface::kBare:
      place.corner.y = inset - kStatisticsBareLift;
      place.radius = 0;
      if (shape.portrait) {
        place.corner = {kStatisticsBarePortraitX,
                        kStatisticsBarePortraitY - kStatisticsBareLift};
        place.room = width - kStatisticsBarePortraitTrim + kStatisticsBareReach;
      }
      break;
  }
  return place;
}

void PlaceBareShade(const PanelShape& shape, StatisticsPanelLayout& panel) {
  if (panel.surface != StatisticsSurface::kBare) {
    return;
  }
  const float top = panel.panel.y + kStatisticsBareLift;
  const float right =
      panel.panel.Right() - (shape.compact ? 0 : kStatisticsBareReach);
  if (shape.portrait) {
    panel.shade = {panel.panel.x - kStatisticsShadeStart,
                   top - kStatisticsPortraitShadeTop, 0, 0};
    panel.shade.width = right + kStatisticsPortraitShadeRight - panel.shade.x;
    panel.shade.height =
        panel.panel.Bottom() + kStatisticsPortraitShadeBottom - panel.shade.y;
    panel.shade_fade_bottom = kStatisticsPortraitShadeFade;
    return;
  }
  panel.shade = {panel.panel.x - kStatisticsShadeStart,
                 top - kStatisticsShadeStart, 0, 0};
  panel.shade.width = right + kStatisticsShadeRight - panel.shade.x;
  panel.shade.height =
      panel.panel.Bottom() + kStatisticsShadeBottom - panel.shade.y;
  panel.shade_fade_right = kStatisticsShadeFadeRight;
  panel.shade_fade_bottom = kStatisticsShadeFadeBottom;
}

void PlaceButtons(const PanelShape& shape, StatisticsPanelLayout& panel) {
  float end = kStatisticsActionInset;
  float top = kStatisticsActionInset;
  float second = kStatisticsActionSecond;
  if (panel.surface == StatisticsSurface::kGlass) {
    end += kStatisticsGlassBorder;
    top += kStatisticsGlassBorder;
    second += kStatisticsGlassBorder;
  } else if (panel.surface == StatisticsSurface::kBare) {
    end = 0;
    top = 0;
    second -= kStatisticsActionInset;
  }
  panel.close = ButtonAt(panel.panel, end, top, shape.rtl);
  if (!shape.tv && !shape.slim) {
    panel.copy = ButtonAt(panel.panel, end, second, shape.rtl);
  }
}

void Shift(StatisticsPanelLayout& panel, float amount) {
  for (StatisticsText& text : panel.rows) {
    text.origin.y -= amount;
  }
  for (StatisticsText& text : panel.labels) {
    text.origin.y -= amount;
  }
  if (!panel.graphs.has_value()) {
    return;
  }
  panel.graphs->area.y -= amount;
  for (StatisticsMark& mark : panel.graphs->marks) {
    mark.box.y -= amount;
  }
  for (StatisticsGraph& graph : panel.graphs->graphs) {
    graph.plot.y -= amount;
    for (auto* rects : {&graph.stalls, &graph.bars}) {
      for (Rect& rect : *rects) {
        rect.y -= amount;
      }
    }
    for (auto* runs : {&graph.areas, &graph.lines}) {
      for (std::vector<Point>& run : *runs) {
        for (Point& point : run) {
          point.y -= amount;
        }
      }
    }
  }
}

float ValueWidth(const PanelShape& shape, float room, bool columns) {
  if (shape.small) {
    return shape.narrow_rows ? room : room - kStatisticsActionSpace;
  }
  if (shape.portrait) {
    return room;
  }
  if (!columns) {
    return 0;
  }
  return std::min(shape.metrics.value,
                  room - shape.metrics.column_gap - shape.metrics.graph_width);
}

struct CodeShape {
  float side;
  float gap;
  float radius;
  float icon;
  float code_gap;
  float swipe_font;
};

CodeShape CodeShapeOf(Size viewport) {
  CodeShape shape{.side = kStatisticsSquare,
                  .gap = kStatisticsSquareGap,
                  .radius = kStatisticsSquareRadius,
                  .icon = kStatisticsArrow,
                  .code_gap = kStatisticsCodeGap,
                  .swipe_font = kStatisticsSwipeFont};
  if (viewport.height > viewport.width) {
    shape.side = kStatisticsSquarePortrait;
  } else if (viewport.width < kSmallPlayerWidth) {
    shape = {.side = kStatisticsSquareSmall,
             .gap = kStatisticsSquareGapSmall,
             .radius = kStatisticsSquareRadiusSmall,
             .icon = kStatisticsArrowSmall,
             .code_gap = kStatisticsCodeGapSmall,
             .swipe_font = kStatisticsSwipeFontSmall};
    if (viewport.width < kNarrowPlayerWidth) {
      shape.side = kStatisticsSquareNarrow;
      shape.code_gap = kStatisticsCodeGapNarrow;
      shape.swipe_font = kStatisticsSwipeFontNarrow;
    }
  }
  return shape;
}

float BottomLimit(const StatisticsInput& input, const PanelShape& shape,
                  float inset) {
  const float height = input.viewport.height;
  float limit = shape.compact || shape.portrait
                    ? height - inset
                    : height - kStatisticsBarReserve - kStatisticsClearance;
  if (!input.band.Empty()) {
    limit = std::min(limit, input.band.y - inset);
  }
  return limit;
}

}

float StatisticsCodeLift(float height, float block_height,
                         std::optional<float> controls_top) {
  constexpr float kClearance = 10;
  const float block_bottom = (height + block_height) / 2;
  if (!controls_top.has_value() || *controls_top - block_bottom >= kClearance) {
    return 0;
  }
  return std::max(0.0F, (height - *controls_top) / 2);
}

std::optional<StatisticsCodeLayout> PlaceStatisticsCode(
    const StatisticsInput& input) {
  const auto& statistics = input.view_model->modes.statistics;
  if (!statistics.has_value() || !statistics->code.has_value()) {
    return std::nullopt;
  }
  const umbra::ui::StatisticsCode& code = *statistics->code;
  const Writer writer(input);
  const auto [width, height] = input.viewport;
  const bool portrait = height > width;
  const CodeShape shape = CodeShapeOf(input.viewport);
  constexpr auto count = static_cast<float>(umbra::ui::kStatisticsCode.size());
  const float room = (portrait ? height : width) - ((count + 1) * shape.gap);
  const float side = std::min(shape.side, room / count);
  const float length = (count * side) + ((count - 1) * shape.gap);
  StatisticsCodeLayout layout;
  layout.radius = shape.radius;
  layout.surface = input.surface;
  layout.area = {0, 0, width, height};
  layout.result = code.result;
  layout.changed_us = code.changed_us;
  layout.entered = code.entered.size();
  const float swipe_line = shape.swipe_font * kStatisticsWide.line_height;
  const float extra = code.touch ? shape.code_gap + swipe_line : 0.0F;
  const float block = (portrait ? length : side) + extra;
  const float top = (height - block) / 2;
  layout.lift = StatisticsCodeLift(height, block, input.controls_top);
  const float left = (width - (portrait ? side : length)) / 2;
  const float icon = side < shape.side
                         ? std::min(shape.icon, side * kStatisticsArrowShare)
                         : shape.icon;
  for (std::size_t index = 0; index < layout.squares.size(); ++index) {
    StatisticsSquare& square = layout.squares.at(index);
    const float step = static_cast<float>(index) * (side + shape.gap);
    square.box = {left + (portrait ? 0 : step), top + (portrait ? step : 0),
                  side, side};
    const Point centre = square.box.Centre();
    square.icon = {centre.x - (icon / 2), centre.y - (icon / 2), icon, icon};
    square.entered = index < code.entered.size();
    square.last = square.entered && index + 1 == code.entered.size();
    square.arrow =
        ArrowOf(square.entered ? code.entered.at(index)
                               : umbra::ui::kStatisticsCode.at(index));
  }
  if (code.touch) {
    StatisticsText swipe = writer.Make(writer.Resolve("statistics.swipe"),
                                       shape.swipe_font, kStatisticsSwipeAlpha);
    swipe.origin = {(width - Writer::Width(swipe)) / 2,
                    writer.Baseline(shape.swipe_font, top + block - swipe_line,
                                    swipe_line)};
    layout.swipe = std::move(swipe);
  }
  layout.label = writer.Resolve("statistics.code");
  layout.progress = writer.Resolve(
      "statistics.progress",
      {umbra::ui::TextArg{
           .name = "entered",
           .value = static_cast<std::int64_t>(code.entered.size())},
       umbra::ui::TextArg{
           .name = "total",
           .value = static_cast<std::int64_t>(layout.squares.size())}});
  return layout;
}

StatisticsSurface StatisticsSurfaceNamed(std::string_view name) {
  if (name == "bare") {
    return StatisticsSurface::kBare;
  }
  if (name == "glass") {
    return StatisticsSurface::kGlass;
  }
  if (name == "corner") {
    return StatisticsSurface::kCorner;
  }
  return StatisticsSurface::kBox;
}

std::optional<StatisticsPanelLayout> PlaceStatisticsPanel(
    const StatisticsInput& input) {
  const auto& statistics = input.view_model->modes.statistics;
  if (!statistics.has_value() || !statistics->panel ||
      input.readings == nullptr) {
    return std::nullopt;
  }
  const std::optional<PanelShape> shape = ShapeOf(input);
  if (!shape.has_value()) {
    return std::nullopt;
  }
  const StatisticsMetrics& metrics = shape->metrics;
  const Writer writer(input);
  const auto [width, height] = input.viewport;
  StatisticsPanelLayout panel;
  panel.small = shape->small;
  panel.slim = shape->slim;
  panel.label = writer.Resolve("statistics.title");
  panel.copied = input.copied;
  panel.surface = shape->surface;
  const float inset = shape->compact || shape->portrait
                          ? kStatisticsInsetCompact
                          : kStatisticsInset;
  const PanelPlace place = Placed(*shape, width);
  const float room = place.room;
  const float padding = metrics.pad_start + metrics.pad_end;
  const float terms = metrics.term + metrics.term_gap;
  const StatisticsGroups groups = StatisticsRows(
      *input.readings, *input.catalogue, input.last_code, shape->small);
  for (const auto& group : groups) {
    for (const StatisticsRow& row : group) {
      panel.spoken.push_back(absl::StrCat(row.label, ": ", row.value));
    }
  }
  const bool columns = !shape->small && !shape->portrait && !shape->slim;
  const float value_width = ValueWidth(*shape, room - padding - terms, columns);
  float panel_width = room;
  if (shape->slim) {
    panel_width = std::min(room, padding + metrics.graph_width);
  } else if (columns) {
    panel_width = padding + terms + value_width + metrics.column_gap +
                  metrics.graph_width;
  }
  const auto [x, y] = place.corner;
  const Point origin{x + metrics.pad_start, y + metrics.pad_top};
  float content = 0;
  if (!shape->slim) {
    content = ListHeight(writer, *shape, groups, std::max(value_width, 1.0F),
                         origin, &panel.rows);
  }
  if (!shape->small) {
    GraphsBuilder graphs(input, writer, *shape, panel);
    if (shape->slim) {
      content = graphs.Place(origin, panel_width - padding);
    } else if (shape->portrait) {
      const float gap = 10;
      content += gap + graphs.Place({origin.x, origin.y + content + gap},
                                    panel_width - padding);
    } else {
      content = std::max(
          content,
          graphs.Place(
              {origin.x + terms + value_width + metrics.column_gap, origin.y},
              metrics.graph_width));
    }
  }
  panel.content_height = content + metrics.pad_top + metrics.pad_bottom;
  const bool touch_bar = shape->small && input.view_model->modes.touch_input &&
                         !input.band.Empty();
  const float limit = shape->small ? (touch_bar ? input.band.y : height)
                                   : BottomLimit(input, *shape, inset) - y;
  panel.panel = {x, y, panel_width,
                 shape->small
                     ? std::max(0.0F, limit)
                     : std::max(0.0F, std::min(panel.content_height, limit))};
  panel.radius = place.radius;
  panel.scroll =
      std::clamp(input.scroll, 0.0F,
                 std::max(0.0F, panel.content_height - panel.panel.height));
  Shift(panel, panel.scroll);
  PlaceButtons(*shape, panel);
  PlaceBareShade(*shape, panel);
  return panel;
}

}
