#include "umbra/theme/layout.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

bool InAdBand(const ControlView& control) {
  return control.id == ControlId::kSkipAd ||
         control.id == ControlId::kAdLearnMore;
}

class Placer {
 public:
  Placer(const theme::ThemeLayout& layout,
         const std::vector<ControlView>& controls)
      : layout_(&layout), controls_(&controls) {
    for (const theme::LayoutSlot& slot : layout.slots) {
      for (const std::string& name : slot.controls) {
        listed_.insert(name);
      }
    }
  }

  LayoutSection Run() {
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
        section.ad_band.push_back(control.id);
      }
    }
    return section;
  }

 private:
  [[nodiscard]] const ControlView* Find(std::string_view name) const {
    const auto found = std::ranges::find_if(
        *controls_,
        [name](const ControlView& control) { return control.name == name; });
    return found == controls_->end() ? nullptr : &*found;
  }

  [[nodiscard]] static bool Placeable(const ControlView& control) {
    return control.id != ControlId::kSeekBar && !InAdBand(control);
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
      for (const ControlView& control : *controls_) {
        if (!listed_.contains(control.name)) {
          Take(&control, result);
        }
      }
    }
    return result;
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
  std::set<std::string> listed_;
  std::set<ControlId> placed_;
};

std::vector<std::vector<ControlId>> FocusRows(
    const LayoutSection& layout, const std::vector<ControlView>& controls) {
  const auto focusable = [&controls](ControlId id) {
    const ControlView* control = FindControl(controls, id);
    return control != nullptr && control->focusable;
  };
  std::vector<std::vector<ControlId>> rows;
  for (const LayoutRegionView& region : layout.regions) {
    for (const LayoutRowView& row : region.rows) {
      std::vector<ControlId> ids;
      for (const LayoutItemView& item : row.items) {
        std::ranges::copy_if(item.controls, std::back_inserter(ids), focusable);
      }
      if (!ids.empty()) {
        rows.push_back(std::move(ids));
      }
    }
  }
  std::vector<ControlId> band;
  std::ranges::copy_if(layout.ad_band, std::back_inserter(band), focusable);
  if (!band.empty()) {
    rows.push_back(std::move(band));
  }
  return rows;
}

ControlId Landing(const std::vector<ControlId>& row, std::size_t index) {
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

}

LayoutSection PlaceLayout(const theme::ThemeLayout& layout,
                          const std::vector<ControlView>& controls) {
  return Placer(layout, controls).Run();
}

std::vector<FocusEdges> BuildLayoutFocusEdges(
    const LayoutSection& layout, const std::vector<ControlView>& controls,
    bool control_bar_rtl) {
  const std::vector<std::vector<ControlId>> rows = FocusRows(layout, controls);
  std::vector<FocusEdges> edges;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    const std::vector<ControlId>& row = rows[r];
    for (std::size_t i = 0; i < row.size(); ++i) {
      FocusEdges edge;
      edge.id = row[i];
      if (i > 0) {
        edge.left = row[i - 1];
      }
      if (i + 1 < row.size()) {
        edge.right = row[i + 1];
      }
      if (control_bar_rtl) {
        std::swap(edge.left, edge.right);
      }
      if (row[i] != ControlId::kVolume) {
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
    const std::vector<ControlView>& controls, const UiConfig& config) {
  if (config.theme_layout == nullptr) {
    return BuildFocusEdges(controls, config.ControlBarRtl());
  }
  return BuildLayoutFocusEdges(PlaceLayout(*config.theme_layout, controls),
                               controls, config.ControlBarRtl());
}
}
