#ifndef UMBRA_THEME_LIBRARY_H_
#define UMBRA_THEME_LIBRARY_H_

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/colour.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

enum class PublisherState { kEmbedded, kUnverified };

struct ThemeInfo {
  std::string id;
  PublisherState publisher = PublisherState::kEmbedded;
};

class ThemeLibrary {
 public:
  bool AddEmbedded(std::span<const EmbeddedTheme> themes,
                   std::vector<Diagnostic>& diagnostics);

  [[nodiscard]] std::vector<ThemeInfo> Themes() const;

  [[nodiscard]] std::string_view DefaultId() const;

  [[nodiscard]] std::unique_ptr<ThemeFeed> Open(
      std::string_view id, std::span<const std::string> options,
      Palette palette, std::vector<Diagnostic>& diagnostics) const;

 private:
  struct Entry {
    std::string id;
    std::span<const std::uint8_t> compiled;
    SharedThemeData shared;
  };

  std::vector<Entry> entries_;
};

}

#endif
