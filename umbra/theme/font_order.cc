#include "umbra/theme/font_order.h"

#include <algorithm>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"

namespace umbra::theme {

namespace {

bool IsKeyword(const std::string& entry) {
  return entry == kInheritedFontKeyword || entry == kSystemFontKeyword;
}

}

std::optional<std::string> FontFamilyListProblem(
    std::span<const std::string> entries,
    const std::set<std::string>& bundled_keys) {
  if (entries.empty()) {
    return std::string("a font family lists at least one entry");
  }
  for (const std::string& entry : entries) {
    if (!IsKeyword(entry) && !bundled_keys.contains(entry)) {
      return absl::StrCat(
          "a font family names a bundled font key, inherit or system, and ",
          entry, " is none of them");
    }
  }
  if (entries.back() != kSystemFontKeyword) {
    return std::string("a font family ends with system");
  }
  return std::nullopt;
}

std::vector<FontChoice> ResolveFontOrder(
    std::span<const std::string> entries,
    const std::set<std::string>& accepted_bundled_keys) {
  std::vector<FontChoice> order;
  const auto push = [&order](FontSource source, const std::string& key) {
    FontChoice choice{.source = source, .key = key};
    if (std::ranges::find(order, choice) == order.end()) {
      order.push_back(std::move(choice));
    }
  };
  for (const std::string& entry : entries) {
    if (entry == kInheritedFontKeyword) {
      push(FontSource::kInherited, "");
    } else if (entry == kSystemFontKeyword) {
      push(FontSource::kSystem, "");
    } else if (accepted_bundled_keys.contains(entry)) {
      push(FontSource::kBundled, entry);
    }
  }
  const auto system = std::ranges::find_if(order, [](const FontChoice& choice) {
    return choice.source == FontSource::kSystem;
  });
  if (system != order.end()) {
    std::rotate(system, system + 1, order.end());
  } else {
    push(FontSource::kSystem, "");
  }
  return order;
}

}
