#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "absl/strings/str_cat.h"
#include "json_access.h"
#include "manifest_internal.h"
#include "umbra/base/json.h"

namespace umbra::theme {
namespace {

class LayoutChecker {
 public:
  LayoutChecker(ManifestContext& context, std::string member,
                const base::JsonValue::Object& layout)
      : context_(&context), member_(std::move(member)), layout_(&layout) {}

  void Run() {
    CheckClasses();
    CheckSlots();
    CheckRest();
    CheckRegions();
    CheckPlacements();
  }

 private:
  [[nodiscard]] bool IsSlot(std::string_view name) const {
    return std::ranges::any_of(
        context_->contract->layout_slots,
        [name](const std::string& slot) { return slot == name; });
  }

  void CheckClasses() {
    const base::JsonValue::Array* classes =
        AsArray(Member(*layout_, "classes"));
    std::set<std::string> seen;
    bool valid = classes != nullptr && !classes->empty();
    if (valid) {
      for (const base::JsonValue& item : *classes) {
        const std::string* name = AsString(&item);
        if (name == nullptr ||
            !context_->contract->layout_classes.contains(*name) ||
            !seen.insert(*name).second) {
          valid = false;
        }
      }
    }
    if (!valid) {
      context_->Error("theme.layout.class", Child(member_, "classes"),
                      "a layout serves one or more distinct classes of "
                      "desktop, mobile and tv");
    }
  }

  void CheckSlots() {
    const base::JsonValue* value = Member(*layout_, "slots");
    const base::JsonValue::Object* slots = AsObject(value);
    if (slots == nullptr) {
      context_->Error("theme.layout.slots", Child(member_, "slots"),
                      "a layout declares its slots as an object");
      return;
    }
    for (const base::JsonMember& slot : *slots) {
      const std::string slot_member = Child(Child(member_, "slots"), slot.key);
      if (!IsSlot(slot.key)) {
        context_->Error(
            "theme.layout.slot", slot_member,
            absl::StrCat(slot.key, " is not a slot of the contract"));
        continue;
      }
      declared_.insert(slot.key);
      CheckControls(slot_member, slot.value);
    }
  }

  void CheckControls(const std::string& member, const base::JsonValue& value) {
    const base::JsonValue::Array* controls = AsArray(&value);
    if (controls == nullptr) {
      context_->Error("theme.layout.slots", member,
                      "a slot lists its controls in an array");
      return;
    }
    if (controls->size() >
        static_cast<size_t>(context_->contract->max_controls_per_slot)) {
      context_->Error(
          "theme.layout.limit", member,
          absl::StrCat("a slot holds at most ",
                       context_->contract->max_controls_per_slot, " controls"));
    }
    std::set<std::string> seen;
    for (size_t index = 0; index < controls->size(); ++index) {
      const std::string item = Child(member, index);
      const std::string* name = AsString(&(*controls)[index]);
      if (name == nullptr) {
        context_->Error("theme.layout.control", item, "a control is a name");
      } else if (context_->contract->unplaceable_controls.contains(*name)) {
        context_->Error(
            "theme.layout.unplaceable", item,
            absl::StrCat(*name, " cannot be placed; the player draws it"));
      } else if (!context_->contract->placeable_controls.contains(*name)) {
        context_->Error(
            "theme.layout.control", item,
            absl::StrCat(*name, " is not a control of the contract"));
      } else if (!seen.insert(*name).second) {
        context_->Error("theme.layout.control", item,
                        absl::StrCat(*name, " is listed twice in one slot"));
      }
    }
  }

  void CheckRest() {
    const std::string* rest = AsString(Member(*layout_, "rest"));
    if (rest == nullptr || !IsSlot(*rest)) {
      context_->Error("theme.layout.rest", Child(member_, "rest"),
                      "a layout names the slot that receives the remaining "
                      "controls");
      return;
    }
    rest_ = *rest;
  }

  void CheckRegions() {
    const base::JsonValue::Object* regions =
        AsObject(Member(*layout_, "regions"));
    if (regions == nullptr || regions->empty()) {
      context_->Error("theme.layout.region", Child(member_, "regions"),
                      "a layout has one or more regions");
      return;
    }
    for (const base::JsonMember& region : *regions) {
      const std::string region_member =
          Child(Child(member_, "regions"), region.key);
      if (!context_->contract->layout_regions.contains(region.key)) {
        context_->Error(
            "theme.layout.region", region_member,
            absl::StrCat(region.key, " is not a region of the contract"));
        continue;
      }
      CheckRegion(region_member, region.value);
    }
  }

  void CheckRegion(const std::string& member, const base::JsonValue& value) {
    const base::JsonValue::Object* region = AsObject(&value);
    const base::JsonValue::Array* rows =
        region == nullptr ? nullptr : AsArray(Member(*region, "rows"));
    if (rows == nullptr || rows->empty() ||
        rows->size() > static_cast<size_t>(context_->contract->max_rows)) {
      context_->Error("theme.layout.limit", Child(member, "rows"),
                      absl::StrCat("a region has one to ",
                                   context_->contract->max_rows, " rows"));
      return;
    }
    if (const base::JsonValue* surface = Member(*region, "surface")) {
      const std::string* name = AsString(surface);
      if (name == nullptr || !context_->surface_names.contains(*name)) {
        context_->Error("theme.layout.surface", Child(member, "surface"),
                        "a region names a surface the theme defines");
      }
    }
    for (size_t index = 0; index < rows->size(); ++index) {
      CheckRow(Child(Child(member, "rows"), index), (*rows)[index]);
    }
  }

  void CheckRow(const std::string& member, const base::JsonValue& value) {
    const base::JsonValue::Array* items = AsArray(&value);
    if (items == nullptr || items->empty() ||
        items->size() >
            static_cast<size_t>(context_->contract->max_items_per_row)) {
      context_->Error(
          "theme.layout.limit", member,
          absl::StrCat("a row has one to ",
                       context_->contract->max_items_per_row, " items"));
      return;
    }
    size_t growing = 0;
    for (size_t index = 0; index < items->size(); ++index) {
      if (CheckItem(Child(member, index), (*items)[index])) {
        ++growing;
        if (growing == 2) {
          context_->Error("theme.layout.grow", Child(member, index),
                          "a row has at most one growing item");
        }
      }
    }
  }

  bool CheckItem(const std::string& member, const base::JsonValue& value) {
    const base::JsonValue::Object* item = AsObject(&value);
    const std::string* name =
        item == nullptr ? nullptr : AsString(Member(*item, "item"));
    if (name == nullptr || !context_->contract->layout_items.contains(*name)) {
      context_->Error("theme.layout.item", member,
                      "an item is progress, spacer, time_primary, "
                      "time_secondary, title or slot");
      return false;
    }
    bool grows = false;
    if (const base::JsonValue* grow = Member(*item, "grow")) {
      const std::optional<bool> flag = AsBool(grow);
      if (!flag.has_value() ||
          !context_->contract->growing_items.contains(*name)) {
        context_->Error("theme.layout.grow", Child(member, "grow"),
                        absl::StrCat(*name, " cannot grow"));
      } else {
        grows = *flag;
      }
    }
    if (*name == "progress") {
      ++progress_;
      if (progress_ == 2) {
        context_->Error("theme.layout.progress", member,
                        "a layout places progress at most once");
      }
    } else if (*name == "slot") {
      const std::string* slot = AsString(Member(*item, "slot"));
      if (slot == nullptr || !IsSlot(*slot)) {
        context_->Error("theme.layout.slot", Child(member, "slot"),
                        "a slot item names a slot of the contract");
      } else {
        ++placed_[*slot];
        if (placed_[*slot] == 2) {
          context_->Error(
              "theme.layout.placement", Child(member, "slot"),
              absl::StrCat("the slot ", *slot, " is placed more than once"));
        }
      }
    }
    return grows;
  }

  void CheckPlacements() {
    std::set<std::string> required = declared_;
    if (!rest_.empty()) {
      required.insert(rest_);
    }
    for (const std::string& slot : required) {
      if (!placed_.contains(slot)) {
        context_->Error(
            "theme.layout.placement", member_,
            absl::StrCat("the slot ", slot, " is not placed by any row"));
      }
    }
    for (const auto& [slot, count] : placed_) {
      if (!required.contains(slot)) {
        context_->Error("theme.layout.placement", member_,
                        absl::StrCat("the slot ", slot,
                                     " is placed but neither declared nor the "
                                     "rest slot"));
      }
    }
  }

  ManifestContext* context_;
  std::string member_;
  const base::JsonValue::Object* layout_;
  std::set<std::string> declared_;
  std::string rest_;
  std::map<std::string, size_t> placed_;
  size_t progress_ = 0;
};

std::map<std::string, std::set<std::string>> ServedClasses(
    const base::JsonValue::Object* layouts) {
  std::map<std::string, std::set<std::string>> served;
  if (layouts == nullptr) {
    return served;
  }
  for (const base::JsonMember& layout : *layouts) {
    const base::JsonValue::Object* body = AsObject(&layout.value);
    const base::JsonValue::Array* classes =
        body == nullptr ? nullptr : AsArray(Member(*body, "classes"));
    if (classes == nullptr) {
      continue;
    }
    for (const base::JsonValue& item : *classes) {
      if (const std::string* name = AsString(&item)) {
        served[*name].insert(layout.key);
      }
    }
  }
  return served;
}

void CheckDefault(ManifestContext& context, const base::JsonMember& entry,
                  const std::map<std::string, std::set<std::string>>& served) {
  const std::string member = Child("/layoutDefaults", entry.key);
  const std::string* layout = AsString(&entry.value);
  const auto found = served.find(entry.key);
  if (!context.contract->layout_classes.contains(entry.key)) {
    context.Error(
        "theme.layout.defaults", member,
        absl::StrCat(entry.key, " is not a layout class of the contract"));
  } else if (found == served.end()) {
    context.Error("theme.layout.defaults", member,
                  absl::StrCat("no layout serves the class ", entry.key));
  } else if (layout == nullptr || !found->second.contains(*layout)) {
    context.Error("theme.layout.defaults", member,
                  absl::StrCat("the default of ", entry.key,
                               " is a layout that serves that class"));
  }
}

void CheckLayoutDefaults(ManifestContext& context,
                         const base::JsonValue::Object& manifest,
                         const base::JsonValue::Object* layouts) {
  const base::JsonValue* value = Member(manifest, "layoutDefaults");
  if (value == nullptr) {
    return;
  }
  const base::JsonValue::Object* defaults = AsObject(value);
  if (defaults == nullptr) {
    context.Error("theme.manifest.type", "/layoutDefaults",
                  "layoutDefaults must be an object");
    return;
  }
  const std::map<std::string, std::set<std::string>> served =
      ServedClasses(layouts);
  for (const auto& [name, layout_names] : served) {
    if (Member(*defaults, name) == nullptr) {
      context.Error("theme.layout.defaults", "/layoutDefaults",
                    absl::StrCat("the class ", name,
                                 " is served by a layout and has no default"));
    }
  }
  for (const base::JsonMember& entry : *defaults) {
    CheckDefault(context, entry, served);
  }
}

}

void CheckLayouts(ManifestContext& context,
                  const base::JsonValue::Object& manifest) {
  const base::JsonValue* value = Member(manifest, "layouts");
  const base::JsonValue::Object* layouts = AsObject(value);
  if (value != nullptr) {
    if (layouts == nullptr || layouts->empty() ||
        layouts->size() > static_cast<size_t>(context.contract->max_layouts)) {
      context.Error("theme.layout.limit", "/layouts",
                    absl::StrCat("a theme has one to ",
                                 context.contract->max_layouts, " layouts"));
      layouts = nullptr;
    }
  }
  if (layouts != nullptr) {
    for (const base::JsonMember& layout : *layouts) {
      const std::string member = Child("/layouts", layout.key);
      if (!IsThemeName(layout.key)) {
        context.Error("theme.layout.name", member,
                      "a layout name is a lower-case name");
      }
      const base::JsonValue::Object* body = AsObject(&layout.value);
      if (body == nullptr) {
        context.Error("theme.manifest.type", member,
                      "a layout must be an object");
        continue;
      }
      LayoutChecker(context, member, *body).Run();
    }
  }
  CheckLayoutDefaults(context, manifest, layouts);
}

}
