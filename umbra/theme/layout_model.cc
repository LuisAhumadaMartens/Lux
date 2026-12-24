#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "manifest_internal.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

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
