#ifndef LUX_DESKTOP_UI_STATISTICS_H_
#define LUX_DESKTOP_UI_STATISTICS_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/text_shaper.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

inline constexpr double kStatisticsWindowSeconds = 60;

struct StatisticsPoint {
  double age_s = 0;
  std::optional<double> buffer_s;
  std::optional<double> bandwidth_bps;
  std::optional<double> quality_bps;
  std::optional<double> dropped;
  std::optional<double> latency_s;
  bool stalled = false;
  friend bool operator==(const StatisticsPoint&,
                         const StatisticsPoint&) = default;
};

enum class StatisticsCap : std::uint8_t { kNone, kDisplay, kDecode, kSetting };

struct StatisticsReadings {
  int width = 0;
  int height = 0;
  std::optional<double> fps;
  std::string codec;
  std::string codec_string;
  std::string range;
  bool chosen = false;
  StatisticsCap cap = StatisticsCap::kNone;
  std::string audio_name;
  std::string audio_codec;
  bool recorded = false;
  std::uint64_t stalls = 0;
  double stalled_s = 0;
  std::uint64_t switches = 0;
  std::uint64_t dropped = 0;
  std::optional<std::uint64_t> presented;
  std::optional<bool> hardware;
  std::optional<double> startup_s;
  std::optional<double> bitrate_kbps;
  bool live = false;
  std::string version;
  std::string session;
  std::vector<StatisticsPoint> points;
  friend bool operator==(const StatisticsReadings&,
                         const StatisticsReadings&) = default;
};

struct StatisticsRow {
  std::string id;
  std::string label;
  std::string value;
  friend bool operator==(const StatisticsRow&, const StatisticsRow&) = default;
};

using StatisticsGroups = std::array<std::vector<StatisticsRow>, 3>;

[[nodiscard]] std::string StatisticsDecimal(double value);

[[nodiscard]] StatisticsGroups StatisticsRows(
    const StatisticsReadings& readings, const StringCatalogue& catalogue,
    std::optional<int> last_code, bool all);
[[nodiscard]] std::string StatisticsCopyText(const StatisticsReadings& readings,
                                             const StringCatalogue& catalogue,
                                             std::optional<int> last_code);
[[nodiscard]] int StatisticsReadingAt(float fraction);
[[nodiscard]] const StatisticsPoint* StatisticsPointAt(
    const std::vector<StatisticsPoint>& points,
    std::optional<int> seconds_back);

enum class StatisticsSurface : std::uint8_t { kBox, kBare, kGlass, kCorner };

[[nodiscard]] StatisticsSurface StatisticsSurfaceNamed(std::string_view name);

struct StatisticsText {
  std::string text;
  ShapedText shaped;
  Point origin;
  float font_size = 0;
  float alpha = 1;
  bool bold = false;
};

struct StatisticsSquare {
  Rect box;
  Rect icon;
  IconId arrow = IconId::kArrowUp;
  bool entered = false;
  bool last = false;
};

struct StatisticsCodeLayout {
  Rect area;
  std::array<StatisticsSquare, 5> squares;
  float radius = 0;
  float lift = 0;
  StatisticsSurface surface = StatisticsSurface::kBox;
  std::optional<StatisticsText> swipe;
  umbra::ui::StatisticsCodeResult result =
      umbra::ui::StatisticsCodeResult::kPending;
  std::int64_t changed_us = 0;
  std::size_t entered = 0;
  std::string label;
  std::string progress;
};

enum class StatisticsMarkKind : std::uint8_t { kLineKey, kAreaKey, kStallKey };

struct StatisticsMark {
  Rect box;
  StatisticsMarkKind kind = StatisticsMarkKind::kLineKey;
};

struct StatisticsGraph {
  Rect plot;
  std::vector<Rect> stalls;
  std::vector<std::vector<Point>> areas;
  std::vector<std::vector<Point>> lines;
  std::vector<Rect> bars;
  float area_alpha = 0;
};

struct StatisticsGraphs {
  Rect area;
  std::array<StatisticsGraph, 3> graphs;
  std::vector<StatisticsMark> marks;
  std::optional<float> reading_x;
  float second_width = 0;
  float radius = 0;
  bool filled = true;
};

struct StatisticsButton {
  Rect box;
  Rect icon;
  Rect hit;
};

struct StatisticsPanelLayout {
  Rect panel;
  float radius = 0;
  StatisticsSurface surface = StatisticsSurface::kBox;
  Rect shade;
  float shade_fade_right = 0;
  float shade_fade_bottom = 0;
  bool small = false;
  bool slim = false;
  std::vector<StatisticsText> rows;
  std::vector<StatisticsText> labels;
  std::optional<StatisticsGraphs> graphs;
  StatisticsButton close;
  std::optional<StatisticsButton> copy;
  bool copied = false;
  float content_height = 0;
  float scroll = 0;
  std::string label;
  std::vector<std::string> spoken;
};

struct StatisticsInput {
  Size viewport;
  Rect band;
  std::optional<float> controls_top = std::nullopt;
  const umbra::ui::ViewModel* view_model = nullptr;
  const TextShaper* shaper = nullptr;
  const StringCatalogue* catalogue = nullptr;
  const StatisticsReadings* readings = nullptr;
  std::optional<int> seconds_back;
  std::optional<int> last_code;
  float scroll = 0;
  bool copied = false;
  bool touch = false;
  StatisticsSurface surface = StatisticsSurface::kBox;
};

struct StatisticsPaint {
  std::int64_t now_us = 0;
  std::int64_t readings_us = 0;
  bool reduced_motion = false;
  bool television = false;
  bool glass = false;
};

inline constexpr std::int64_t kStatisticsCodeGlideUs = 300'000;
inline constexpr CubicBezier kStatisticsCodeGlide{
    .x1 = 0.4, .y1 = 0, .x2 = 0.2, .y2 = 1};

[[nodiscard]] float StatisticsCodeLift(float height, float block_height,
                                       std::optional<float> controls_top);
void PaintStatisticsCode(DrawList& list, const StatisticsCodeLayout& code,
                         const StatisticsPaint& paint, float lift);
void PaintStatisticsPanel(DrawList& list, const StatisticsPanelLayout& panel,
                          const StatisticsPaint& paint);

[[nodiscard]] std::optional<StatisticsCodeLayout> PlaceStatisticsCode(
    const StatisticsInput& input);
[[nodiscard]] std::optional<StatisticsPanelLayout> PlaceStatisticsPanel(
    const StatisticsInput& input);

}

#endif
