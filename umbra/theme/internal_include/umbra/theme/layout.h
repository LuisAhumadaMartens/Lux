#ifndef UMBRA_THEME_LAYOUT_H_
#define UMBRA_THEME_LAYOUT_H_

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/base/json.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

enum class LayoutItemKind {
  kProgress,
  kSpacer,
  kTimePrimary,
  kTimeSecondary,
  kTitle,
  kSlot
};

struct LayoutItem {
  LayoutItemKind kind = LayoutItemKind::kSpacer;
  std::string slot;
  bool grow = false;
  friend bool operator==(const LayoutItem&, const LayoutItem&) = default;
};

struct LayoutRow {
  std::vector<LayoutItem> items;
  friend bool operator==(const LayoutRow&, const LayoutRow&) = default;
};

struct LayoutRegion {
  std::string name;
  std::string surface;
  std::vector<LayoutRow> rows;
  friend bool operator==(const LayoutRegion&, const LayoutRegion&) = default;
};

struct LayoutSlot {
  std::string name;
  std::vector<std::string> controls;
  friend bool operator==(const LayoutSlot&, const LayoutSlot&) = default;
};

struct ThemeLayout {
  std::string name;
  std::vector<std::string> classes;
  std::vector<LayoutSlot> slots;
  std::string rest;
  std::vector<LayoutRegion> regions;

  [[nodiscard]] bool Serves(std::string_view layout_class) const;
  [[nodiscard]] const LayoutSlot* FindSlot(std::string_view slot) const;
  friend bool operator==(const ThemeLayout&, const ThemeLayout&) = default;
};

struct LayoutSet {
  std::vector<ThemeLayout> layouts;
  std::map<std::string, std::string> defaults;

  [[nodiscard]] const ThemeLayout* Find(std::string_view name) const;
};

[[nodiscard]] LayoutSet ReadLayouts(const base::JsonValue::Object& manifest,
                                    const Contract& contract);

class LayoutSelector {
 public:
  explicit LayoutSelector(LayoutSet set) : set_(std::move(set)) {}

  bool Select(std::string_view layout_class, std::string_view requested,
              std::vector<Diagnostic>& diagnostics);

  [[nodiscard]] std::shared_ptr<const ThemeLayout> Current() const {
    return current_;
  }
  [[nodiscard]] const LayoutSet& Set() const { return set_; }

 private:
  LayoutSet set_;
  std::shared_ptr<const ThemeLayout> current_;
};

}

#endif
