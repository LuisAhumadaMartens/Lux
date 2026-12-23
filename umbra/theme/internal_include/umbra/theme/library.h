#ifndef UMBRA_THEME_LIBRARY_H_
#define UMBRA_THEME_LIBRARY_H_

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/contract.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

enum class PublisherState { kEmbedded };

struct ThemeInfo {
  std::string id;
  PublisherState publisher = PublisherState::kEmbedded;
};

class ThemeLibrary {
 public:
  explicit ThemeLibrary(const Contract& contract) : contract_(&contract) {}

  bool AddEmbedded(std::span<const EmbeddedTheme> themes,
                   std::vector<Diagnostic>& diagnostics);

  [[nodiscard]] std::vector<ThemeInfo> Themes() const;

  [[nodiscard]] std::string_view DefaultId() const;

  [[nodiscard]] std::unique_ptr<ThemeResolver> Load(
      std::string_view id, std::vector<Diagnostic>& diagnostics) const;

  [[nodiscard]] std::unique_ptr<ThemeFeed> Open(
      std::string_view id, Selection selection,
      std::vector<Diagnostic>& diagnostics) const;

 private:
  struct Entry {
    std::string id;
    std::span<const std::uint8_t> bundle;
  };

  const Contract* contract_;
  std::vector<Entry> entries_;
};

}

#endif
