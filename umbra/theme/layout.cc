#include "umbra/theme/layout.h"

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

constexpr std::array<std::string_view, 4> kRegionOrder{"top", "centre",
                                                       "bottom", "edge"};

std::vector<std::string> Strings(const base::JsonValue* value) {
  std::vector<std::string> result;
  const base::JsonValue::Array* array = AsArray(value);
  if (array == nullptr) {
    return result;
  }
  for (const base::JsonValue& item : *array) {
    if (const std::string* text = AsString(&item)) {
      result.push_back(*text);
    }
  }
  return result;
}

std::string Text(const base::JsonValue::Object& object, std::string_view key) {
  const std::string* text = AsString(Member(object, key));
  return text == nullptr ? std::string() : *text;
}

bool ItemKind(std::string_view name, LayoutItemKind& kind) {
  static constexpr std::array<std::pair<std::string_view, LayoutItemKind>, 6>
      kKinds{{{"progress", LayoutItemKind::kProgress},
              {"spacer", LayoutItemKind::kSpacer},
              {"time_primary", LayoutItemKind::kTimePrimary},
              {"time_secondary", LayoutItemKind::kTimeSecondary},
              {"title", LayoutItemKind::kTitle},
              {"slot", LayoutItemKind::kSlot}}};
  for (const auto& [text, value] : kKinds) {
    if (text == name) {
      kind = value;
      return true;
    }
  }
  return false;
}

LayoutRow ReadRow(const base::JsonValue& value) {
  LayoutRow row;
  const base::JsonValue::Array* items = AsArray(&value);
  if (items == nullptr) {
    return row;
  }
  for (const base::JsonValue& entry : *items) {
    const base::JsonValue::Object* object = AsObject(&entry);
    LayoutItem item;
    if (object == nullptr || !ItemKind(Text(*object, "item"), item.kind)) {
      continue;
    }
    item.slot = Text(*object, "slot");
    item.grow = AsBool(Member(*object, "grow")).value_or(false);
    row.items.push_back(std::move(item));
  }
  return row;
}

std::vector<LayoutRegion> ReadRegions(const base::JsonValue::Object& layout) {
  std::vector<LayoutRegion> regions;
  const base::JsonValue::Object* declared = AsObject(Member(layout, "regions"));
  if (declared == nullptr) {
    return regions;
  }
  for (const std::string_view name : kRegionOrder) {
    const base::JsonValue::Object* body = AsObject(Member(*declared, name));
    if (body == nullptr) {
      continue;
    }
    LayoutRegion region;
    region.name = std::string(name);
    region.surface = Text(*body, "surface");
    if (const base::JsonValue::Array* rows = AsArray(Member(*body, "rows"))) {
      for (const base::JsonValue& row : *rows) {
        region.rows.push_back(ReadRow(row));
      }
    }
    regions.push_back(std::move(region));
  }
  return regions;
}

ThemeLayout ReadLayout(const std::string& name,
                       const base::JsonValue::Object& body) {
  ThemeLayout layout;
  layout.name = name;
  layout.classes = Strings(Member(body, "classes"));
  layout.rest = Text(body, "rest");
  if (const base::JsonValue::Object* slots = AsObject(Member(body, "slots"))) {
    for (const base::JsonMember& slot : *slots) {
      layout.slots.push_back(
          LayoutSlot{.name = slot.key, .controls = Strings(&slot.value)});
    }
  }
  layout.regions = ReadRegions(body);
  return layout;
}

void Reject(std::vector<Diagnostic>& diagnostics, std::string_view layout_class,
            std::string message) {
  Report(diagnostics, Severity::kError, "theme.layout.select",
         std::string(kManifestFile),
         absl::StrCat("/layoutDefaults/", layout_class), std::move(message));
}

}

bool ThemeLayout::Serves(std::string_view layout_class) const {
  return std::ranges::find(classes, layout_class) != classes.end();
}

const LayoutSlot* ThemeLayout::FindSlot(std::string_view slot) const {
  const auto found = std::ranges::find_if(
      slots, [slot](const LayoutSlot& item) { return item.name == slot; });
  return found == slots.end() ? nullptr : &*found;
}

const ThemeLayout* LayoutSet::Find(std::string_view name) const {
  const auto found = std::ranges::find_if(
      layouts, [name](const ThemeLayout& item) { return item.name == name; });
  return found == layouts.end() ? nullptr : &*found;
}

LayoutSet ReadLayouts(const base::JsonValue::Object& manifest,
                      const Contract& contract) {
  LayoutSet set;
  if (const base::JsonValue::Object* layouts =
          AsObject(Member(manifest, "layouts"))) {
    for (const base::JsonMember& entry : *layouts) {
      if (const base::JsonValue::Object* body = AsObject(&entry.value)) {
        set.layouts.push_back(ReadLayout(entry.key, *body));
      }
    }
  }
  if (const base::JsonValue::Object* defaults =
          AsObject(Member(manifest, "layoutDefaults"))) {
    for (const base::JsonMember& entry : *defaults) {
      const std::string* name = AsString(&entry.value);
      if (name != nullptr && contract.layout_classes.contains(entry.key)) {
        set.defaults[entry.key] = *name;
      }
    }
  }
  return set;
}

bool LayoutSelector::Select(std::string_view layout_class,
                            std::string_view requested,
                            std::vector<Diagnostic>& diagnostics) {
  const auto fallback = set_.defaults.find(std::string(layout_class));
  if (fallback == set_.defaults.end()) {
    Reject(
        diagnostics, layout_class,
        absl::StrCat("the theme has no layout for the class ", layout_class));
    return false;
  }
  const std::string_view name =
      requested.empty() ? fallback->second : requested;
  const ThemeLayout* layout = set_.Find(name);
  if (layout == nullptr) {
    Reject(diagnostics, layout_class,
           absl::StrCat("the theme has no layout named ", name));
    return false;
  }
  if (!layout->Serves(layout_class)) {
    Reject(diagnostics, layout_class,
           absl::StrCat("the layout ", name, " does not serve the class ",
                        layout_class));
    return false;
  }
  if (current_ == nullptr || !(*current_ == *layout)) {
    current_ = std::make_shared<const ThemeLayout>(*layout);
  }
  return true;
}

}
