#include "umbra/theme/compiler.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/options.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/theme_fonts.h"

namespace umbra::theme {

namespace {

void AppendNumber(std::string& output, size_t value) {
  for (unsigned shift = 0; shift < 32; shift += 8) {
    output.push_back(static_cast<char>((value >> shift) & 0xFFU));
  }
}

void AppendText(std::string& output, std::string_view text) {
  AppendNumber(output, text.size());
  output.append(text);
}

std::vector<std::string> Entries(const OptionDeclarations& declared,
                                 size_t combination) {
  std::vector<std::string> entries;
  for (const auto& [name, option] : std::views::reverse(declared)) {
    entries.push_back(name + "=" +
                      option.values.at(combination % option.values.size()));
    combination /= option.values.size();
  }
  return entries;
}

template <typename T>
class Table {
 public:
  size_t Index(const T& entry) {
    const auto [found, added] = indices_.try_emplace(entry, ordered_.size());
    if (added) {
      ordered_.push_back(entry);
    }
    return found->second;
  }

  [[nodiscard]] const std::vector<T>& Ordered() const { return ordered_; }

 private:
  std::map<T, size_t> indices_;
  std::vector<T> ordered_;
};

struct Tables {
  Table<std::string> fragments;
  Table<std::vector<size_t>> chunks;
  Table<std::vector<size_t>> bodies;

  size_t Add(std::string_view body) {
    static constexpr std::string_view kEnd = "},";
    std::vector<size_t> pieces;
    while (!body.empty()) {
      const size_t found = body.find(kEnd);
      const size_t length =
          found == std::string_view::npos ? body.size() : found + kEnd.size();
      pieces.push_back(fragments.Index(std::string(body.substr(0, length))));
      body.remove_prefix(length);
    }
    std::vector<size_t> parts;
    for (size_t first = 0; first < pieces.size();
         first += kMaxCompiledChunkFragments) {
      const size_t count =
          std::min(kMaxCompiledChunkFragments, pieces.size() - first);
      const auto begin = pieces.begin() + static_cast<std::ptrdiff_t>(first);
      parts.push_back(
          chunks.Index({begin, begin + static_cast<std::ptrdiff_t>(count)}));
    }
    return bodies.Index(parts);
  }
};

void AppendLists(std::string& output,
                 const std::vector<std::vector<size_t>>& lists) {
  AppendNumber(output, lists.size());
  for (const std::vector<size_t>& list : lists) {
    AppendNumber(output, list.size());
    for (const size_t entry : list) {
      AppendNumber(output, entry);
    }
  }
}

std::vector<Contexts> CompiledContexts(
    const std::vector<std::string>& schemes,
    const std::vector<std::string>& densities) {
  std::vector<Contexts> all;
  for (const std::string& scheme : schemes) {
    for (const bool high_contrast : {false, true}) {
      for (const std::string& density : densities) {
        for (const bool reduced_motion : {false, true}) {
          for (const bool hdr : {false, true}) {
            all.push_back(Contexts{.scheme = scheme,
                                   .high_contrast = high_contrast,
                                   .density = density,
                                   .reduced_motion = reduced_motion,
                                   .hdr = hdr});
          }
        }
      }
    }
  }
  return all;
}

struct Variants {
  Tables tables;
  std::vector<size_t> bodies;
  std::vector<std::string> settings;

  bool Add(const ResolvedTheme& theme, size_t combination,
           std::vector<Diagnostic>& diagnostics) {
    if (settings.size() == combination) {
      settings.push_back(ProjectThemeSettings(theme));
    }
    const SectionBodies projected = ProjectTheme(theme);
    for (const std::string& body : projected |
                                       std::views::take(kResolvedSectionCount) |
                                       std::views::drop(1)) {
      if (body.size() > kMaxCompiledBodyBytes) {
        Report(diagnostics, Severity::kError, "theme.compile.size",
               "theme.json", "", "a compiled section is larger than the limit");
        return false;
      }
      bodies.push_back(tables.Add(body));
    }
    return true;
  }
};

void AppendTexts(std::string& output, const std::vector<std::string>& texts) {
  AppendNumber(output, texts.size());
  for (const std::string& text : texts) {
    AppendText(output, text);
  }
}

void AppendRegion(std::string& output, const LayoutRegion& region) {
  AppendText(output, region.name);
  AppendText(output, region.surface);
  AppendNumber(output, region.rows.size());
  for (const LayoutRow& row : region.rows) {
    AppendNumber(output, row.items.size());
    for (const LayoutItem& item : row.items) {
      AppendNumber(output, static_cast<size_t>(item.kind));
      AppendText(output, item.slot);
      AppendNumber(output, item.grow ? 1 : 0);
    }
  }
}

void AppendLayouts(std::string& output, const LayoutSet& set) {
  AppendNumber(output, set.layouts.size());
  for (const ThemeLayout& layout : set.layouts) {
    AppendText(output, layout.name);
    AppendTexts(output, layout.classes);
    AppendNumber(output, layout.slots.size());
    for (const LayoutSlot& slot : layout.slots) {
      AppendText(output, slot.name);
      AppendTexts(output, slot.controls);
    }
    AppendText(output, layout.rest);
    AppendNumber(output, layout.regions.size());
    for (const LayoutRegion& region : layout.regions) {
      AppendRegion(output, region);
    }
  }
  AppendNumber(output, set.defaults.size());
  for (const auto& [layout_class, name] : set.defaults) {
    AppendText(output, layout_class);
    AppendText(output, name);
  }
}

std::optional<size_t> Combinations(const OptionDeclarations& declared) {
  size_t combinations = 1;
  for (const auto& [name, option] : declared) {
    if (option.values.empty() ||
        option.values.size() > kMaxOptionCombinations / combinations) {
      return std::nullopt;
    }
    combinations *= option.values.size();
  }
  return combinations;
}

}

std::optional<std::string> CompileTheme(const ThemeResolver& resolver,
                                        std::vector<Diagnostic>& diagnostics,
                                        const ThemeFonts& fonts) {
  const OptionDeclarations declared = resolver.Options();
  const std::optional<size_t> combinations = Combinations(declared);
  if (!combinations.has_value()) {
    Report(diagnostics, Severity::kError, "theme.compile.options", "theme.json",
           "/options",
           "a compiled theme has at most " +
               std::to_string(kMaxOptionCombinations) +
               " combinations of option values");
    return std::nullopt;
  }
  const std::vector<std::string>& schemes = resolver.Schemes();
  const std::vector<std::string> densities = resolver.Densities();
  if (schemes.empty() || schemes.size() > kMaxCompiledAxisValues ||
      densities.empty() || densities.size() > kMaxCompiledAxisValues) {
    Report(diagnostics, Severity::kError, "theme.compile.contexts",
           "theme.json", "",
           "a compiled theme needs between one and " +
               std::to_string(kMaxCompiledAxisValues) +
               " schemes and densities");
    return std::nullopt;
  }
  const std::string font_body =
      fonts.families.empty() ? std::string() : ProjectFonts(fonts);
  if (font_body.size() > kMaxCompiledBodyBytes) {
    Report(diagnostics, Severity::kError, "theme.compile.size", "theme.json",
           "/fonts", "the compiled fonts are larger than the limit");
    return std::nullopt;
  }
  const std::vector<Contexts> contexts = CompiledContexts(schemes, densities);
  std::string id;
  Variants variants;
  for (size_t combination = 0; combination < *combinations; ++combination) {
    for (const Palette palette : kPalettes) {
      for (const Contexts& context : contexts) {
        Selection selection;
        selection.options = Entries(declared, combination);
        selection.palette = palette;
        selection.contexts = context;
        const std::shared_ptr<const ResolvedTheme> theme =
            resolver.Resolve(selection, diagnostics);
        if (theme == nullptr ||
            !variants.Add(*theme, combination, diagnostics)) {
          return std::nullopt;
        }
        id = theme->id;
      }
    }
  }
  std::string output;
  AppendText(output, id);
  AppendNumber(output, declared.size());
  for (const auto& [name, option] : declared) {
    AppendText(output, name);
    AppendNumber(output, option.values.size());
    size_t initial = 0;
    for (size_t index = 0; index < option.values.size(); ++index) {
      AppendText(output, option.values[index]);
      if (option.values[index] == option.default_value) {
        initial = index;
      }
    }
    AppendNumber(output, initial);
  }
  AppendTexts(output, schemes);
  AppendTexts(output, densities);
  AppendTexts(output, variants.settings);
  AppendLayouts(output, resolver.Layouts());
  AppendText(output, font_body);
  const size_t fragments_at = output.size();
  AppendNumber(output, variants.tables.fragments.Ordered().size());
  for (const std::string& fragment : variants.tables.fragments.Ordered()) {
    AppendText(output, fragment);
  }
  const size_t structure_at = output.size();
  AppendLists(output, variants.tables.chunks.Ordered());
  AppendLists(output, variants.tables.bodies.Ordered());
  AppendNumber(output, variants.bodies.size() / kCompiledSectionCount);
  for (const size_t body : variants.bodies) {
    AppendNumber(output, body);
  }
  std::string header(kCompiledMagic);
  AppendNumber(header, kCompiledFormat);
  AppendNumber(header, static_cast<size_t>(kProjectionSchema));
  AppendNumber(header, kResolvedSectionCount);
  AppendNumber(header, kCompiledHeaderBytes + fragments_at);
  AppendNumber(header, kCompiledHeaderBytes + structure_at);
  return header + output;
}

}
