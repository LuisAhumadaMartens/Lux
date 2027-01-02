#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/theme_files.h"

namespace {

void DecodeSection(std::string_view body) {
  static_cast<void>(umbra::theme::DecodeThemeId(body));
  static_cast<void>(umbra::theme::DecodeTokensSection(body));
  static_cast<void>(umbra::theme::DecodeIconsSection(body));
  static_cast<void>(umbra::theme::DecodeDecorationsSection(body));
  static_cast<void>(umbra::theme::DecodeAnimationsSection(body));
}

}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, size_t size) {
  DecodeSection({reinterpret_cast<const char*>(data), size});
  std::optional<umbra::theme::CompiledTheme> theme =
      umbra::theme::ReadCompiledTheme(std::span(data, size));
  if (!theme.has_value()) {
    return 0;
  }
  std::vector<std::string> entries;
  for (const auto& [name, option] : theme->options) {
    entries.push_back(name + "=" + option.values.back());
  }
  std::vector<umbra::theme::Contexts> contexts;
  for (const std::string_view scheme : theme->schemes) {
    for (const std::string_view density : theme->densities) {
      contexts.push_back({.scheme = std::string(scheme),
                          .high_contrast = true,
                          .density = std::string(density),
                          .reduced_motion = true,
                          .hdr = true});
    }
  }
  std::vector<std::pair<std::string, std::string>> layouts;
  for (const auto& layout : theme->layouts.layouts) {
    for (const std::string& layout_class : layout.classes) {
      layouts.emplace_back(layout_class, layout.name);
    }
  }
  std::vector<umbra::theme::Diagnostic> diagnostics;
  const std::unique_ptr<umbra::theme::ThemeFeed> feed =
      umbra::theme::OpenCompiledTheme(*std::move(theme), entries,
                                      umbra::theme::Palette::kSrgb,
                                      diagnostics);
  if (feed != nullptr) {
    for (const umbra::theme::Palette palette : umbra::theme::kPalettes) {
      for (const umbra::theme::Contexts& context : contexts) {
        feed->Select(palette, context, diagnostics);
      }
    }
    for (const auto& body : feed->Bodies()) {
      DecodeSection(body);
    }
    for (const auto& [layout_class, name] : layouts) {
      static_cast<void>(feed->SelectLayout(layout_class, name, diagnostics));
      static_cast<void>(feed->SelectLayout(layout_class, {}, diagnostics));
    }
  }
  return 0;
}
