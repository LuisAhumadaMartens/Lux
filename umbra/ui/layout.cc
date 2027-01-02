#include "umbra/theme/layout.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

bool InAdBand(const ControlView& control) {
  return control.id == ControlId::kSkipAd ||
         control.id == ControlId::kAdLearnMore || control.leads_ads;
}

class Placer {
 public:
  Placer(const theme::ThemeLayout& layout,
         const std::vector<ControlView>& controls,
         const std::vector<std::string>& control_order)
      : layout_(&layout), controls_(&controls), control_order_(&control_order) {
    for (const theme::LayoutSlot& slot : layout.slots) {
      for (const std::string& name : slot.controls) {
        listed_.insert(name);
      }
    }
  }

  LayoutSection Run(bool ads_beside_play, bool volume_beside_play,
                    bool split_live) {
    LayoutSection section;
    section.active = true;
    section.name = layout_->name;
    for (const theme::LayoutRegion& region : layout_->regions) {
      LayoutRegionView view;
      view.name = region.name;
      view.surface = region.surface;
      for (const theme::LayoutRow& row : region.rows) {
        view.rows.push_back(PlaceRow(row));
      }
      section.regions.push_back(std::move(view));
    }
    for (const ControlView& control : *controls_) {
      if (InAdBand(control)) {
        section.ad_band.insert(
            control.leads_ads ? section.ad_band.begin() : section.ad_band.end(),
            control.id);
      }
    }
    if (volume_beside_play) {
      MoveVolumeBesidePlay(section);
    }
    if (split_live) {
      MoveLiveAfterProgress(section);
    }
    if (ads_beside_play) {
      MoveAdsBesidePlay(section);
    }
    return section;
  }

 private:
  static LayoutItemView* SlotWithPlay(LayoutSection& section) {
    for (LayoutRegionView& region : section.regions) {
      for (LayoutRowView& row : region.rows) {
        for (LayoutItemView& item : row.items) {
          if (item.kind == theme::LayoutItemKind::kSlot &&
              std::ranges::find(item.controls, ControlId::kPlayPause) !=
                  item.controls.end()) {
            return &item;
          }
        }
      }
    }
    return nullptr;
  }

  static void MoveVolumeBesidePlay(LayoutSection& section) {
    LayoutItemView* const play = SlotWithPlay(section);
    if (play == nullptr) {
      return;
    }
    std::vector<ControlId> moved;
    for (LayoutRegionView& region : section.regions) {
      for (LayoutRowView& row : region.rows) {
        for (LayoutItemView& item : row.items) {
          for (const ControlId id : {ControlId::kMute, ControlId::kVolume}) {
            if (std::erase(item.controls, id) > 0) {
              moved.push_back(id);
            }
          }
        }
      }
    }
    const auto after =
        std::next(std::ranges::find(play->controls, ControlId::kPlayPause));
    play->controls.insert(after, moved.begin(), moved.end());
  }
  static void MoveLiveAfterProgress(LayoutSection& section) {
    using theme::LayoutItemKind;
    for (LayoutRegionView& region : section.regions) {
      for (LayoutRowView& row : region.rows) {
        const auto primary =
            std::ranges::find_if(row.items, [](const auto& item) {
              return item.kind == LayoutItemKind::kTimePrimary;
            });
        if (row.items.end() - primary < 4 ||
            std::next(primary)->kind != LayoutItemKind::kProgress ||
            std::next(primary)->controls.empty() ||
            std::next(primary, 2)->kind != LayoutItemKind::kTimeSecondary ||
            std::next(primary, 3)->kind != LayoutItemKind::kSlot) {
          continue;
        }
        const auto leading =
            std::find_if(row.items.begin(), primary, [](const auto& item) {
              return std::ranges::find(item.controls, ControlId::kLive) !=
                     item.controls.end();
            });
        if (leading == primary) {
          continue;
        }
        std::erase(leading->controls, ControlId::kLive);
        row.items.insert(std::next(primary, 3),
                         LayoutItemView{.kind = LayoutItemKind::kSlot,
                                        .slot = "live_clock",
                                        .grow = false,
                                        .controls = {ControlId::kLive}});
        return;
      }
    }
  }

  static void MoveAdsBesidePlay(LayoutSection& section) {
    for (LayoutRegionView& region : section.regions) {
      for (LayoutRowView& row : region.rows) {
        const LayoutItemView* play = nullptr;
        LayoutItemView* last = nullptr;
        for (LayoutItemView& item : row.items) {
          if (item.kind != theme::LayoutItemKind::kSlot) {
            continue;
          }
          last = &item;
          if (std::ranges::find(item.controls, ControlId::kPlayPause) !=
              item.controls.end()) {
            play = &item;
          }
        }
        if (play == nullptr) {
          continue;
        }
        const auto at =
            last == play
                ? last->controls.end()
                : std::ranges::find_if_not(last->controls, [](ControlId id) {
                    return id == ControlId::kMute || id == ControlId::kVolume;
                  });
        last->controls.insert(at, section.ad_band.begin(),
                              section.ad_band.end());
        section.ad_band.clear();
        return;
      }
    }
  }

  [[nodiscard]] const ControlView* Find(std::string_view name) const {
    const auto found = std::ranges::find_if(
        *controls_,
        [name](const ControlView& control) { return control.name == name; });
    return found == controls_->end() ? nullptr : &*found;
  }

  [[nodiscard]] static bool Placeable(const ControlView& control) {
    return control.id != ControlId::kSeekBar &&
           control.id != ControlId::kReplayCentre &&
           control.id != ControlId::kUpNextPlay &&
           control.id != ControlId::kUpNextCancel && !InAdBand(control);
  }

  void Take(const ControlView* control, std::vector<ControlId>& out) {
    if (control != nullptr && Placeable(*control) &&
        placed_.insert(control->id).second) {
      out.push_back(control->id);
    }
  }

  std::vector<ControlId> SlotControls(const std::string& name) {
    std::vector<ControlId> result;
    if (const theme::LayoutSlot* slot = layout_->FindSlot(name)) {
      for (const std::string& control : slot->controls) {
        Take(Find(control), result);
      }
    }
    if (name == layout_->rest) {
      for (const ControlView* control : Unlisted()) {
        Take(control, result);
      }
    }
    return result;
  }

  [[nodiscard]] std::vector<const ControlView*> Unlisted() const {
    std::vector<const ControlView*> unlisted;
    for (const ControlView& control : *controls_) {
      if (!listed_.contains(control.name)) {
        unlisted.push_back(&control);
      }
    }
    std::ranges::stable_sort(unlisted, {}, [this](const ControlView* control) {
      return ControlOrderIndex(*control_order_, control->name);
    });
    return unlisted;
  }

  LayoutRowView PlaceRow(const theme::LayoutRow& row) {
    LayoutRowView view;
    for (const theme::LayoutItem& item : row.items) {
      LayoutItemView placed;
      placed.kind = item.kind;
      placed.slot = item.slot;
      placed.grow = item.grow;
      if (item.kind == theme::LayoutItemKind::kSlot) {
        placed.controls = SlotControls(item.slot);
      } else if (item.kind == theme::LayoutItemKind::kProgress) {
        const ControlView* seek = Find("seek_bar");
        if (seek != nullptr && placed_.insert(seek->id).second) {
          placed.controls.push_back(seek->id);
        }
      }
      view.items.push_back(std::move(placed));
    }
    return view;
  }

  const theme::ThemeLayout* layout_;
  const std::vector<ControlView>* controls_;
  const std::vector<std::string>* control_order_;
  std::set<std::string> listed_;
  std::set<ControlId> placed_;
};

using Row = std::vector<ControlId>;

bool IsSeekRow(const Row& row) {
  return row.size() == 1 && row.front() == ControlId::kSeekBar;
}

void AppendRow(Row ids, std::vector<Row>& rows) {
  const auto seek = std::ranges::find(ids, ControlId::kSeekBar);
  if (seek != ids.end()) {
    ids.erase(seek);
    rows.push_back({ControlId::kSeekBar});
  }
  if (!ids.empty()) {
    rows.push_back(std::move(ids));
  }
}

void JoinLoneVolume(std::vector<Row>& rows) {
  const Row lone{ControlId::kVolume};
  const auto found = std::ranges::find(rows, lone);
  if (found == rows.end()) {
    return;
  }
  const auto takes_volume = [](const Row& row) { return !IsSeekRow(row); };
  const auto before = std::find_if(std::make_reverse_iterator(found),
                                   rows.rend(), takes_volume);
  if (before != rows.rend()) {
    before->push_back(ControlId::kVolume);
  } else {
    const auto after = std::find_if(std::next(found), rows.end(), takes_volume);
    if (after == rows.end()) {
      return;
    }
    after->insert(after->begin(), ControlId::kVolume);
  }
  rows.erase(found);
}

void ShareRow(const Row& band, Row& row) {
  for (const ControlId id : band) {
    row.insert(id == ControlId::kSkipAd ? row.end() : row.begin(), id);
  }
}

std::vector<Row> FocusRows(const LayoutSection& layout,
                           const std::vector<ControlView>& controls,
                           AdControlsPlacement ad_controls) {
  const auto focusable = [&controls](ControlId id) {
    const ControlView* control = FindControl(controls, id);
    return control != nullptr && control->focusable;
  };
  std::vector<Row> rows;
  if (focusable(ControlId::kReplayCentre)) {
    rows.push_back({ControlId::kReplayCentre});
  }
  Row card;
  std::ranges::copy_if(
      std::array{ControlId::kUpNextPlay, ControlId::kUpNextCancel},
      std::back_inserter(card), focusable);
  AppendRow(std::move(card), rows);
  for (const Row& row : LayoutRows(layout, ad_controls)) {
    Row ids;
    std::ranges::copy_if(row, std::back_inserter(ids), focusable);
    AppendRow(std::move(ids), rows);
  }
  JoinLoneVolume(rows);
  return rows;
}

ControlId Landing(const Row& row, std::size_t index) {
  const std::size_t start = std::min(index, row.size() - 1);
  if (row[start] != ControlId::kVolume) {
    return row[start];
  }
  for (std::size_t distance = 1; distance < row.size(); ++distance) {
    if (start + distance < row.size() &&
        row[start + distance] != ControlId::kVolume) {
      return row[start + distance];
    }
    if (start >= distance && row[start - distance] != ControlId::kVolume) {
      return row[start - distance];
    }
  }
  return row[start];
}

FocusEdges HorizontalEdges(const Row& row, std::size_t index, bool has_seek) {
  FocusEdges edge;
  edge.id = row[index];
  if (has_seek && row.size() == 1 && edge.id == ControlId::kVolume) {
    edge.left = ControlId::kSeekBar;
    edge.right = ControlId::kSeekBar;
    return edge;
  }
  if (index > 0) {
    edge.left = row[index - 1];
  }
  if (index + 1 < row.size()) {
    edge.right = row[index + 1];
  }
  return edge;
}

}

LayoutSection PlaceLayout(const std::vector<ControlView>& controls,
                          const UiState& state, const UiConfig& config) {
  const TimeMode time_mode = EffectiveTimeMode(state, config);
  const bool styled = config.control_spacing.has_value();
  const bool split_live = styled && state.media.live &&
                          HasLiveDvr(state.media) && !InAdBreak(state) &&
                          !LiveEnded(state) &&
                          (time_mode == TimeMode::kSplitTotal ||
                           time_mode == TimeMode::kSplitRemaining);
  const bool ads_beside_play =
      styled && config.ad_controls == AdControlsPlacement::kBottomRow;
  return Placer(*config.theme_layout, controls, config.control_order)
      .Run(ads_beside_play, config.volume_beside_play, split_live);
}

std::vector<std::vector<ControlId>> LayoutRows(
    const LayoutSection& layout, AdControlsPlacement ad_controls) {
  std::vector<Row> rows;
  std::optional<std::size_t> docked;
  std::optional<std::size_t> bottom_last;
  std::optional<std::size_t> edge_last;
  for (const LayoutRegionView& region : layout.regions) {
    const bool bottom = region.name == "bottom";
    const bool edge = region.name == "edge";
    for (const LayoutRowView& row : region.rows) {
      if ((bottom || edge) && !docked) {
        docked = rows.size();
      }
      if (bottom) {
        bottom_last = rows.size();
      } else if (edge) {
        edge_last = rows.size();
      }
      Row ids;
      for (const LayoutItemView& item : row.items) {
        ids.insert(ids.end(), item.controls.begin(), item.controls.end());
      }
      rows.push_back(std::move(ids));
    }
  }
  const std::optional<std::size_t> shared =
      bottom_last ? bottom_last : edge_last;
  if (ad_controls == AdControlsPlacement::kBottomRow && shared) {
    ShareRow(layout.ad_band, rows[*shared]);
  } else {
    const std::size_t above = ad_controls == AdControlsPlacement::kOwnRow
                                  ? docked.value_or(rows.size())
                                  : rows.size();
    rows.insert(std::next(rows.begin(), static_cast<std::ptrdiff_t>(above)),
                layout.ad_band);
  }
  return rows;
}

std::vector<FocusEdges> BuildLayoutFocusEdges(
    const LayoutSection& layout, const std::vector<ControlView>& controls,
    AdControlsPlacement ad_controls, bool control_bar_rtl) {
  const std::vector<Row> rows = FocusRows(layout, controls, ad_controls);
  const bool has_seek = std::ranges::any_of(rows, IsSeekRow);
  std::vector<FocusEdges> edges;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    for (std::size_t i = 0; i < rows[r].size(); ++i) {
      FocusEdges edge = HorizontalEdges(rows[r], i, has_seek);
      if (control_bar_rtl) {
        std::swap(edge.left, edge.right);
      }
      if (edge.id != ControlId::kVolume) {
        if (r > 0) {
          edge.up = Landing(rows[r - 1], i);
        }
        if (r + 1 < rows.size()) {
          edge.down = Landing(rows[r + 1], i);
        }
      }
      edges.push_back(edge);
    }
  }
  return edges;
}

std::vector<FocusEdges> BuildFocusEdges(
    const std::vector<ControlView>& controls, const UiState& state,
    const UiConfig& config) {
  if (config.theme_layout == nullptr) {
    return BuildFocusEdges(controls, config.ControlBarRtl());
  }
  return BuildLayoutFocusEdges(PlaceLayout(controls, state, config), controls,
                               config.ad_controls, config.ControlBarRtl());
}
}
