#ifndef UMBRA_THEME_COMPILED_H_
#define UMBRA_THEME_COMPILED_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/colour.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/options.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

inline constexpr std::string_view kCompiledMagic = "LUXC";
inline constexpr std::uint32_t kCompiledFormat = 2;
inline constexpr size_t kMaxOptionCombinations = 64;
inline constexpr size_t kMaxCompiledBodyBytes = 1U << 20U;

inline constexpr std::array<FeedContexts, 4> kCompiledContexts = {
    FeedContexts{.high_contrast = false, .reduced_motion = false},
    FeedContexts{.high_contrast = false, .reduced_motion = true},
    FeedContexts{.high_contrast = true, .reduced_motion = false},
    FeedContexts{.high_contrast = true, .reduced_motion = true}};

struct CompiledTheme {
  std::string_view id;
  OptionDeclarations options;
  LayoutSet layouts;
  std::vector<std::string_view> fragments;
  std::vector<std::vector<std::uint32_t>> bodies;
  std::vector<std::array<std::uint32_t, kThemeSectionCount>> variants;
};

[[nodiscard]] std::optional<CompiledTheme> ReadCompiledTheme(
    std::span<const std::uint8_t> bytes);

[[nodiscard]] size_t CompiledVariantIndex(
    const OptionDeclarations& declared,
    const std::map<std::string, std::string>& chosen, Palette palette,
    const FeedContexts& contexts);

[[nodiscard]] std::unique_ptr<ThemeFeed> OpenCompiledTheme(
    CompiledTheme theme, std::span<const std::string> entries, Palette palette,
    std::vector<Diagnostic>& diagnostics);

}

#endif
