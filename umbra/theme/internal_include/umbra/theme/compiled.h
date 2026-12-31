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
#include "umbra/theme/contexts.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/options.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

inline constexpr std::string_view kCompiledMagic = "LUXC";
inline constexpr std::uint32_t kCompiledFormat = 6;
inline constexpr size_t kCompiledHeaderBytes = 24;
inline constexpr std::uint32_t kSharedFragment = 1U << 31U;
inline constexpr size_t kMaxOptionCombinations = 64;
inline constexpr size_t kMaxCompiledBodyBytes = 1U << 20U;

inline constexpr size_t kMaxCompiledAxisValues = 8;
inline constexpr size_t kMaxCompiledChunkFragments = 8;
inline constexpr size_t kCompiledSectionCount = kResolvedSectionCount - 1;

struct CompiledTheme {
  std::string_view id;
  OptionDeclarations options;
  std::vector<std::string_view> schemes;
  std::vector<std::string_view> densities;
  std::vector<std::string_view> settings;
  std::map<std::string, std::vector<std::string_view>> overlays;
  LayoutSet layouts;
  std::vector<std::string_view> fragments;
  std::vector<std::vector<std::uint32_t>> chunks;
  std::vector<std::vector<std::uint32_t>> bodies;
  std::vector<std::array<std::uint32_t, kCompiledSectionCount>> variants;
  std::string_view fonts = kNoFonts;
};

[[nodiscard]] std::optional<CompiledTheme> ReadCompiledTheme(
    std::span<const std::uint8_t> bytes, const SharedThemeData& shared = {});

[[nodiscard]] std::optional<std::string> OverlaySettings(
    std::string_view settings, std::span<const std::string_view> overlays);

[[nodiscard]] size_t CompiledVariantCount(size_t combinations, size_t schemes,
                                          size_t densities);

[[nodiscard]] std::optional<size_t> CompiledVariantIndex(
    const CompiledTheme& theme,
    const std::map<std::string, std::string>& chosen, Palette palette,
    const Contexts& contexts);

[[nodiscard]] std::unique_ptr<ThemeFeed> OpenCompiledTheme(
    CompiledTheme theme, std::span<const std::string> entries, Palette palette,
    std::vector<Diagnostic>& diagnostics);

}

#endif
