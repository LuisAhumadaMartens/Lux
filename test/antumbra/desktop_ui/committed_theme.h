#ifndef LUX_TEST_ANTUMBRA_DESKTOP_UI_COMMITTED_THEME_H_
#define LUX_TEST_ANTUMBRA_DESKTOP_UI_COMMITTED_THEME_H_

#include <array>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "lux/desktop_ui/desktop_theme.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/library.h"
#include "umbra/theme/section_decode.h"

namespace lux::desktop_ui::testing {

inline std::optional<DesktopTheme> CommittedTheme(const std::string& name) {
  std::ifstream file(std::string(LUX_UI_THEME_DIR) + "/" + name + ".luxc",
                     std::ios::binary);
  if (!file) {
    return std::nullopt;
  }
  static std::vector<std::unique_ptr<const std::vector<std::uint8_t>>> kept;
  kept.push_back(std::make_unique<const std::vector<std::uint8_t>>(
      std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()));
  const std::string id = "cat.lux.theme." + name;
  const std::array<umbra::theme::EmbeddedTheme, 1> embedded{
      umbra::theme::EmbeddedTheme{.id = id, .compiled = *kept.back()}};
  umbra::theme::ThemeLibrary library;
  std::vector<umbra::theme::Diagnostic> diagnostics;
  if (!library.AddEmbedded(embedded, diagnostics)) {
    return std::nullopt;
  }
  DesktopTheme theme;
  theme.id = id;
  theme.feed = library.Open(id, {}, umbra::theme::Palette::kSrgb, diagnostics);
  if (theme.feed == nullptr) {
    return std::nullopt;
  }
  theme.layout = theme.feed->SelectLayout("desktop", {}, diagnostics);
  return theme;
}

}

#endif
