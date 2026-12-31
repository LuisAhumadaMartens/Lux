#include "umbra/theme/compiler.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "umbra/base/json.h"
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

std::optional<base::JsonValue> SettingsObject(std::string_view text) {
  absl::StatusOr<base::JsonValue> parsed =
      base::ParseJson(text, {.max_nesting = base::JsonLimits{}.max_nesting,
                             .max_entries = kMaxCompiledBodyBytes});
  if (!parsed.ok() ||
      !std::holds_alternative<base::JsonValue::Object>(parsed->value)) {
    return std::nullopt;
  }
  return *std::move(parsed);
}

std::optional<std::string> SettingsChange(std::string_view from,
                                          std::string_view to) {
  const std::optional<base::JsonValue> before = SettingsObject(from);
  const std::optional<base::JsonValue> after = SettingsObject(to);
  if (!before || !after) {
    return std::nullopt;
  }
  base::JsonValue::Object changed;
  for (const base::JsonMember& member :
       std::get<base::JsonValue::Object>(after->value)) {
    const base::JsonValue* old = before->Find(member.key);
    if (old == nullptr || base::SerializeCanonicalJson(*old) !=
                              base::SerializeCanonicalJson(member.value)) {
      changed.push_back(member);
    }
  }
  absl::StatusOr<std::string> change = base::SerializeCanonicalJson(
      base::JsonValue{.value = std::move(changed)});
  if (!change.ok()) {
    return std::nullopt;
  }
  const std::array<std::string_view, 1> overlays{*change};
  if (OverlaySettings(from, overlays) != to) {
    return std::nullopt;
  }
  return *std::move(change);
}

struct OptionAxis {
  size_t stride = 1;
  size_t values = 1;
  size_t initial = 0;
  std::vector<std::string> overlays;

  [[nodiscard]] size_t Value(size_t combination) const {
    return (combination / stride) % values;
  }

  [[nodiscard]] size_t AtInitial(size_t combination) const {
    return combination - (Value(combination) * stride) + (initial * stride);
  }
};

std::vector<std::string> SettingsOnlyOverlays(const Variants& variants,
                                              const OptionAxis& axis) {
  const size_t combinations = variants.settings.size();
  const size_t width = variants.bodies.size() / combinations;
  const std::span<const size_t> bodies(variants.bodies);
  std::vector<std::string> overlays(axis.values);
  overlays[axis.initial] = "{}";
  for (size_t combination = 0; combination < combinations; ++combination) {
    const size_t value = axis.Value(combination);
    if (value == axis.initial) {
      continue;
    }
    const size_t base = axis.AtInitial(combination);
    if (!std::ranges::equal(bodies.subspan(base * width, width),
                            bodies.subspan(combination * width, width))) {
      return {};
    }
    const std::optional<std::string> change =
        SettingsChange(variants.settings[base], variants.settings[combination]);
    if (!change || (!overlays[value].empty() && overlays[value] != *change)) {
      return {};
    }
    overlays[value] = *change;
  }
  return overlays;
}

std::vector<OptionAxis> OptionAxes(const OptionDeclarations& declared,
                                   const Variants& variants) {
  std::vector<OptionAxis> axes;
  size_t stride = variants.settings.size();
  for (const auto& [name, option] : declared) {
    stride /= option.values.size();
    OptionAxis axis{.stride = stride,
                    .values = option.values.size(),
                    .initial = 0,
                    .overlays = {}};
    for (size_t index = 0; index < option.values.size(); ++index) {
      if (option.values[index] == option.default_value) {
        axis.initial = index;
      }
    }
    axis.overlays = SettingsOnlyOverlays(variants, axis);
    axes.push_back(std::move(axis));
  }
  return axes;
}

void DropSettingsOnlyCombinations(const std::vector<OptionAxis>& axes,
                                  Variants& variants) {
  const size_t combinations = variants.settings.size();
  const size_t width = variants.bodies.size() / combinations;
  std::vector<std::string> settings;
  std::vector<size_t> bodies;
  for (size_t combination = 0; combination < combinations; ++combination) {
    const bool dropped =
        std::ranges::any_of(axes, [combination](const OptionAxis& axis) {
          return !axis.overlays.empty() &&
                 axis.Value(combination) != axis.initial;
        });
    if (dropped) {
      continue;
    }
    settings.push_back(variants.settings[combination]);
    for (size_t index = 0; index < width; ++index) {
      bodies.push_back(variants.bodies[(combination * width) + index]);
    }
  }
  variants.settings = std::move(settings);
  variants.bodies = std::move(bodies);
}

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
  const std::vector<OptionAxis> axes = OptionAxes(declared, variants);
  DropSettingsOnlyCombinations(axes, variants);
  std::string output;
  AppendText(output, id);
  AppendNumber(output, declared.size());
  for (size_t position = 0; const auto& [name, option] : declared) {
    const OptionAxis& axis = axes[position++];
    AppendText(output, name);
    AppendNumber(output, option.values.size());
    for (const std::string& value : option.values) {
      AppendText(output, value);
    }
    AppendNumber(output, axis.initial);
    AppendNumber(output, axis.overlays.empty() ? 0 : 1);
    for (const std::string& overlay : axis.overlays) {
      AppendText(output, overlay);
    }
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
