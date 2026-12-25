#include "umbra/text/caption_layout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace umbra::text {
namespace {

constexpr int kMaxAvoidanceSteps = 128;

float Clamp(float value, float low, float high) {
  return std::clamp(value, low, high);
}

CaptionRect SafeRect(const CaptionLayoutInput& input) {
  const float width = std::max(0.0F, input.viewport_width);
  const float height = std::max(0.0F, input.viewport_height);
  const float left = Clamp(input.safe_area.left, 0.0F, width);
  const float right = Clamp(input.safe_area.right, 0.0F, width - left);
  const float top = Clamp(input.safe_area.top, 0.0F, height);
  const float bottom = Clamp(input.safe_area.bottom, 0.0F, height - top);
  return {.x = left,
          .y = top,
          .width = width - left - right,
          .height = height - top - bottom};
}

bool Intersects(const CaptionRect& lhs, const CaptionRect& rhs) {
  return lhs.x < rhs.x + rhs.width && rhs.x < lhs.x + lhs.width &&
         lhs.y < rhs.y + rhs.height && rhs.y < lhs.y + lhs.height;
}

float AlignedStart(float start, float extent, float size,
                   CaptionAlignment alignment) {
  switch (alignment) {
    case CaptionAlignment::kStart:
      return start;
    case CaptionAlignment::kCentre:
      return start + ((extent - size) / 2.0F);
    case CaptionAlignment::kEnd:
      return start + extent - size;
  }
  return start;
}

CaptionRect GridRect(const CaptionCueLayout& cue, const CaptionRect& safe) {
  if (cue.grid_columns <= 0 || cue.grid_rows <= 0) {
    return {};
  }
  const float cell_width = safe.width / static_cast<float>(cue.grid_columns);
  const float cell_height = safe.height / static_cast<float>(cue.grid_rows);
  const int column = std::clamp(cue.grid_column, 0, cue.grid_columns - 1);
  const int row = std::clamp(cue.grid_row, 0, cue.grid_rows - 1);
  const float width =
      Clamp(cue.width, 0.0F,
            cell_width * static_cast<float>(cue.grid_columns - column));
  const float height = Clamp(
      cue.height, 0.0F, cell_height * static_cast<float>(cue.grid_rows - row));
  return {.x = safe.x + (static_cast<float>(column) * cell_width),
          .y = safe.y + (static_cast<float>(row) * cell_height),
          .width = width,
          .height = height};
}

int SnapLineIndex(int line) { return line < 0 ? std::max(0, -line - 1) : line; }

float PercentageOffset(float extent, float percent) {
  return (extent * Clamp(percent, 0.0F, 100.0F)) / 100.0F;
}

bool HasHorizontalSnapGrid(const CaptionCueLayout& cue) {
  return cue.writing_mode == CaptionWritingMode::kHorizontal &&
         cue.snap_line.has_value() && cue.line_height > 0;
}

bool FitsSnapGrid(const CaptionCueLayout& cue, const CaptionRect& safe) {
  if (cue.grid_positioned || !HasHorizontalSnapGrid(cue)) {
    return true;
  }
  if (cue.snap_line.value_or(0) >= 0) {
    return cue.height <= safe.height;
  }
  return std::ceil(cue.height / cue.line_height) <=
         std::floor(safe.height / cue.line_height);
}

struct InitialPlacement {
  CaptionRect rect;
  CaptionRect box;
  CaptionRect requested;
};

InitialPlacement HorizontalRect(const CaptionCueLayout& cue,
                                const CaptionRect& safe, float width,
                                float box_width, float height) {
  CaptionRect rect{.x = 0, .y = 0, .width = width, .height = height};
  const float position =
      safe.x + PercentageOffset(safe.width, cue.position_percent);
  const float requested_left =
      AlignedStart(position, 0.0F, box_width, cue.alignment);
  const float box_left =
      Clamp(requested_left, safe.x, safe.x + safe.width - box_width);
  rect.x = AlignedStart(box_left, box_width, width,
                        cue.text_alignment.value_or(cue.alignment));
  rect.x = Clamp(rect.x, safe.x, safe.x + safe.width - width);
  if (cue.snap_line.has_value()) {
    const int line = *cue.snap_line;
    if (line >= 0) {
      const float row =
          cue.line_height > 0
              ? std::min(static_cast<float>(line),
                         std::floor((safe.height - height) / cue.line_height))
              : 0.0F;
      rect.y = safe.y + (row * cue.line_height);
    } else if (cue.line_height > 0) {
      const float last_row = std::floor(safe.height / cue.line_height);
      const float lines_from_bottom =
          std::max(std::min(-static_cast<float>(line), last_row),
                   std::ceil(height / cue.line_height));
      rect.y = safe.y + safe.height - (lines_from_bottom * cue.line_height);
    } else {
      rect.y = safe.y + safe.height - height;
    }
  } else if (cue.line_percent.has_value()) {
    rect.y = safe.y + PercentageOffset(safe.height, *cue.line_percent);
    if (cue.bottom_anchored) {
      rect.y -= height;
    } else {
      rect.y = AlignedStart(rect.y, 0.0F, height, cue.line_alignment);
    }
  } else {
    rect.y = safe.y + safe.height - height;
  }
  const float requested_top = rect.y;
  rect.y = Clamp(rect.y, safe.y, safe.y + safe.height - height);
  return {.rect = rect,
          .box = {.x = box_left,
                  .y = rect.y,
                  .width = box_width,
                  .height = rect.height},
          .requested = {.x = requested_left,
                        .y = requested_top,
                        .width = box_width,
                        .height = rect.height}};
}

CaptionRect VerticalRect(const CaptionCueLayout& cue, const CaptionRect& safe,
                         float width, float height) {
  CaptionRect rect{.x = 0, .y = 0, .width = width, .height = height};
  const float position =
      safe.y + PercentageOffset(safe.height, cue.position_percent);
  rect.y = AlignedStart(position, 0.0F, height, cue.alignment);
  rect.y = Clamp(rect.y, safe.y, safe.y + safe.height - height);
  const bool right_to_left =
      cue.writing_mode == CaptionWritingMode::kVerticalRl;
  if (cue.snap_line.has_value()) {
    const int line = *cue.snap_line;
    const float offset =
        static_cast<float>(SnapLineIndex(line)) * cue.line_height;
    rect.x =
        right_to_left ? safe.x + safe.width - offset - width : safe.x + offset;
  } else if (cue.line_percent.has_value()) {
    rect.x = safe.x + PercentageOffset(safe.width, *cue.line_percent);
    if (cue.bottom_anchored) {
      rect.x -= width;
    } else {
      rect.x = AlignedStart(rect.x, 0.0F, width, cue.line_alignment);
    }
  } else {
    rect.x = right_to_left ? safe.x + safe.width - width : safe.x;
  }
  rect.x = Clamp(rect.x, safe.x, safe.x + safe.width - width);
  return rect;
}

InitialPlacement InitialRect(const CaptionCueLayout& cue,
                             const CaptionRect& safe) {
  if (cue.grid_positioned) {
    const CaptionRect rect = GridRect(cue, safe);
    return {.rect = rect, .box = rect, .requested = rect};
  }
  const bool horizontal = cue.writing_mode == CaptionWritingMode::kHorizontal;
  const float size = Clamp(cue.size_percent, 0.0F, 100.0F) / 100.0F;
  const float width =
      Clamp(cue.width, 0.0F, safe.width * (horizontal ? size : 1.0F));
  const float height =
      Clamp(cue.height, 0.0F, safe.height * (horizontal ? 1.0F : size));
  if (horizontal) {
    return HorizontalRect(cue, safe, width,
                          cue.box_spans_size ? safe.width * size : width,
                          height);
  }
  const CaptionRect rect = VerticalRect(cue, safe, width, height);
  return {.rect = rect, .box = rect, .requested = rect};
}

bool CoversAny(const CaptionRect& box, std::span<const CaptionRect> areas) {
  return std::ranges::any_of(
      areas, [&](const CaptionRect& area) { return Intersects(box, area); });
}

struct OverlapSearch {
  int region_id;
  std::span<const PositionedCaption> placed;
  std::span<const CaptionCueLayout> cues;
  std::span<const CaptionRect> keep_clear;
  bool vertical;
  float low;
  float high;
  float step;
  bool whole_steps;
  InitialPlacement origin;

  [[nodiscard]] CaptionRect BoxAt(const CaptionRect& candidate) const {
    return {.x = origin.box.x + (candidate.x - origin.rect.x),
            .y = origin.box.y + (candidate.y - origin.rect.y),
            .width = origin.box.width,
            .height = origin.box.height};
  }

  [[nodiscard]] bool Collides(const CaptionRect& candidate) const {
    const CaptionRect box = BoxAt(candidate);
    if (CoversAny(box, keep_clear)) {
      return true;
    }
    return std::ranges::any_of(placed, [&](const PositionedCaption& item) {
      const CaptionCueLayout& other = cues[item.cue_index];
      return (region_id == 0 || other.region_id == 0 ||
              region_id == other.region_id) &&
             Intersects(box, item.box);
    });
  }

  [[nodiscard]] std::optional<CaptionRect> Find(const CaptionRect& rect,
                                                bool toward_start) const {
    CaptionRect candidate = rect;
    float& coordinate = vertical ? candidate.x : candidate.y;
    const float boundary = toward_start ? low : high;
    const float delta = toward_start ? -step : step;
    const float origin = coordinate;
    for (int count = 0; count < kMaxAvoidanceSteps; ++count) {
      if (coordinate == boundary) {
        break;
      }
      const float next = whole_steps
                             ? origin + (static_cast<float>(count + 1) * delta)
                             : coordinate + delta;
      if (whole_steps && (next < low || next > high)) {
        break;
      }
      coordinate = Clamp(next, low, high);
      if (!Collides(candidate)) {
        return candidate;
      }
    }
    return std::nullopt;
  }
};

bool WithinBounds(const CaptionRect& box, const CaptionRect& bounds) {
  return box.x >= bounds.x && box.x <= bounds.x + bounds.width &&
         box.y >= bounds.y && box.y <= bounds.y + bounds.height;
}

void AddCandidates(std::vector<float>& values, float low, float high,
                   float extent, float edge_start, float edge_size) {
  values.push_back(low);
  values.push_back(high);
  values.push_back(edge_start + edge_size);
  values.push_back(edge_start - extent);
}

bool IsNearer(const CaptionRect& candidate, float distance,
              const CaptionRect& best, float best_distance) {
  constexpr float kTolerance = 0.001F;
  if (distance < best_distance - kTolerance) {
    return true;
  }
  if (distance > best_distance + kTolerance) {
    return false;
  }
  if (std::fabs(candidate.y - best.y) > kTolerance) {
    return candidate.y < best.y;
  }
  return candidate.x < best.x - kTolerance;
}

std::optional<CaptionRect> NearestClearPosition(
    const OverlapSearch& search, const CaptionRect& rect,
    const CaptionRect& box, const CaptionRect& bounds,
    const CaptionRect& requested, std::span<const PositionedCaption> placed) {
  std::vector<float> xs = {requested.x};
  std::vector<float> ys = {requested.y};
  const auto add_edges = [&](const CaptionRect& other) {
    AddCandidates(xs, bounds.x, bounds.x + bounds.width, box.width, other.x,
                  other.width);
    AddCandidates(ys, bounds.y, bounds.y + bounds.height, box.height, other.y,
                  other.height);
  };
  for (const PositionedCaption& item : placed) {
    add_edges(item.box);
  }
  std::ranges::for_each(search.keep_clear, add_edges);
  if (placed.empty() && search.keep_clear.empty()) {
    return std::nullopt;
  }
  std::optional<CaptionRect> best;
  CaptionRect best_box;
  float best_distance = 0;
  for (const float y : ys) {
    for (const float x : xs) {
      const CaptionRect candidate_box{
          .x = x, .y = y, .width = box.width, .height = box.height};
      const CaptionRect candidate{.x = rect.x + (x - box.x),
                                  .y = rect.y + (y - box.y),
                                  .width = rect.width,
                                  .height = rect.height};
      if (!WithinBounds(candidate_box, bounds) || search.Collides(candidate)) {
        continue;
      }
      const float distance = std::hypot(x - requested.x, y - requested.y);
      if (!best.has_value() ||
          IsNearer(candidate_box, distance, best_box, best_distance)) {
        best = candidate;
        best_box = candidate_box;
        best_distance = distance;
      }
    }
  }
  return best;
}

std::optional<CaptionRect> AvoidOverlaps(
    const InitialPlacement& initial, const CaptionCueLayout& cue,
    const CaptionRect& safe, std::optional<float> controls_top,
    const std::vector<PositionedCaption>& placed,
    std::span<const CaptionCueLayout> cues,
    std::span<const CaptionRect> keep_clear) {
  const CaptionRect rect = initial.rect;
  if (cue.fixed_position || cue.grid_positioned || cue.width <= 0 ||
      cue.height <= 0) {
    return rect;
  }
  const bool vertical = cue.writing_mode != CaptionWritingMode::kHorizontal;
  const bool snapped = HasHorizontalSnapGrid(cue);
  const bool shift_toward_start = cue.shift_toward_start.value_or(
      cue.region_scroll_up ||
      cue.writing_mode == CaptionWritingMode::kVerticalRl ||
      (cue.writing_mode == CaptionWritingMode::kHorizontal &&
       (cue.snap_line.value_or(-1) < 0 || cue.bottom_anchored)));
  const float low = vertical ? safe.x : safe.y;
  float high = vertical ? safe.x + safe.width - rect.width
                        : safe.y + safe.height - rect.height;
  if (controls_top.has_value() && !vertical) {
    high = std::max(low, std::min(high, *controls_top - rect.height));
  }
  const OverlapSearch search{
      .region_id = cue.region_id,
      .placed = placed,
      .cues = cues,
      .keep_clear = keep_clear,
      .vertical = vertical,
      .low = low,
      .high = high,
      .step = snapped ? cue.line_height : std::max(1.0F, cue.line_height),
      .whole_steps = snapped,
      .origin = initial};
  if (!search.Collides(rect)) {
    return rect;
  }
  if (cue.line_percent.has_value() && !cue.shift_toward_start.has_value() &&
      !snapped && cue.region_id == 0) {
    const CaptionRect box = initial.box;
    const CaptionRect bounds{
        .x = safe.x,
        .y = safe.y,
        .width = std::max(
            0.0F, (vertical ? high : safe.x + safe.width - box.width) - safe.x),
        .height = std::max(
            0.0F,
            (vertical ? safe.y + safe.height - box.height : high) - safe.y)};
    return NearestClearPosition(search, rect, box, bounds, initial.requested,
                                placed)
        .value_or(rect);
  }
  if (const auto preferred = search.Find(rect, shift_toward_start)) {
    return preferred;
  }
  if (const auto alternate = search.Find(rect, !shift_toward_start)) {
    return alternate;
  }
  const float first_unchecked_step =
      static_cast<float>(kMaxAvoidanceSteps + 1) * search.step;
  if (snapped && rect.y - first_unchecked_step < low &&
      rect.y + first_unchecked_step > high) {
    return std::nullopt;
  }
  return rect;
}

std::optional<CaptionRect> Position(
    const InitialPlacement& initial, const CaptionCueLayout& cue,
    const CaptionRect& safe, std::optional<float> controls_top,
    const std::vector<PositionedCaption>& placed,
    std::span<const CaptionCueLayout> cues,
    std::span<const CaptionRect> keep_clear) {
  if (!keep_clear.empty()) {
    const auto clear = AvoidOverlaps(initial, cue, safe, controls_top, placed,
                                     cues, keep_clear);
    if (clear.has_value() &&
        !CoversAny({.x = initial.box.x + (clear->x - initial.rect.x),
                    .y = initial.box.y + (clear->y - initial.rect.y),
                    .width = initial.box.width,
                    .height = initial.box.height},
                   keep_clear)) {
      return clear;
    }
  }
  return AvoidOverlaps(initial, cue, safe, controls_top, placed, cues, {});
}

std::optional<float> ControlsTop(const CaptionLayoutInput& input) {
  if (input.controls_top.has_value() && std::isfinite(*input.controls_top)) {
    return input.controls_top;
  }
  return std::nullopt;
}

void KeepAboveControls(CaptionRect& rect, const CaptionRect& safe,
                       float limit) {
  if (rect.y + rect.height > limit) {
    rect.y = std::max(safe.y, limit - rect.height);
  }
}

std::vector<InitialPlacement> InitialRects(const CaptionLayoutInput& input,
                                           const CaptionRect& safe,
                                           std::optional<float> controls_top) {
  std::vector<InitialPlacement> placements;
  placements.reserve(input.cues.size());
  for (const CaptionCueLayout& cue : input.cues) {
    placements.push_back(InitialRect(cue, safe));
  }
  if (!controls_top.has_value()) {
    return placements;
  }
  float grid_shift = 0;
  float grid_room = safe.height;
  for (std::size_t index = 0; index < placements.size(); ++index) {
    const CaptionRect& rect = placements[index].rect;
    if (input.cues[index].grid_positioned) {
      grid_shift = std::max(grid_shift, rect.y + rect.height - *controls_top);
      grid_room = std::min(grid_room, rect.y - safe.y);
    }
  }
  grid_shift = std::clamp(grid_shift, 0.0F, std::max(0.0F, grid_room));
  for (std::size_t index = 0; index < placements.size(); ++index) {
    InitialPlacement& placement = placements[index];
    if (input.cues[index].grid_positioned) {
      placement.rect.y -= grid_shift;
    } else {
      KeepAboveControls(placement.rect, safe, *controls_top);
    }
    placement.box.y = placement.rect.y;
    placement.requested.y = std::min(placement.requested.y, placement.rect.y);
  }
  return placements;
}

std::vector<PositionedCaption> PlaceCues(
    const CaptionLayoutInput& input, const CaptionRect& safe,
    std::optional<float> controls_top,
    const std::vector<InitialPlacement>& initial,
    std::span<const CaptionRect> keep_clear) {
  std::vector<PositionedCaption> result;
  result.reserve(input.cues.size());
  for (std::size_t index = 0; index < input.cues.size(); ++index) {
    const CaptionCueLayout& cue = input.cues[index];
    if (!FitsSnapGrid(cue, safe)) {
      continue;
    }
    if (const auto rect = Position(initial[index], cue, safe, controls_top,
                                   result, input.cues, keep_clear)) {
      const InitialPlacement& origin = initial[index];
      result.push_back({.rect = *rect,
                        .box = {.x = origin.box.x + (rect->x - origin.rect.x),
                                .y = origin.box.y + (rect->y - origin.rect.y),
                                .width = origin.box.width,
                                .height = origin.box.height},
                        .cue_index = index});
    }
  }
  return result;
}

}

std::vector<PositionedCaption> LayoutCaptions(const CaptionLayoutInput& input) {
  const CaptionRect safe = SafeRect(input);
  const std::optional<float> controls_top = ControlsTop(input);
  const std::vector<InitialPlacement> initial =
      InitialRects(input, safe, controls_top);
  std::vector<PositionedCaption> result =
      PlaceCues(input, safe, controls_top, initial, input.keep_clear);
  if (!input.keep_clear.empty() && result.size() < input.cues.size()) {
    std::vector<PositionedCaption> uncleared =
        PlaceCues(input, safe, controls_top, initial, {});
    if (uncleared.size() > result.size()) {
      return uncleared;
    }
  }
  return result;
}

}
