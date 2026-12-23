#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/theme_files.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, size_t size) {
  std::optional<umbra::theme::CompiledTheme> theme =
      umbra::theme::ReadCompiledTheme(std::span(data, size));
  if (!theme.has_value()) {
    return 0;
  }
  std::vector<std::string> entries;
  for (const auto& [name, option] : theme->options) {
    entries.push_back(name + "=" + option.values.back());
  }
  std::vector<umbra::theme::Diagnostic> diagnostics;
  const std::unique_ptr<umbra::theme::ThemeFeed> feed =
      umbra::theme::OpenCompiledTheme(*std::move(theme), entries,
                                      umbra::theme::Palette::kSrgb,
                                      diagnostics);
  if (feed != nullptr) {
    for (const umbra::theme::Palette palette : umbra::theme::kPalettes) {
      feed->SelectPalette(palette, diagnostics);
    }
  }
  return 0;
}
