#include "umbra/theme/compiled.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "json_access.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/options.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/theme_files.h"
#include "umbra/theme/video_filter.h"

namespace umbra::theme {

namespace {

class Reader {
 public:
  explicit Reader(std::span<const std::uint8_t> bytes)
      : rest_(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
        size_(bytes.size()) {}

  [[nodiscard]] bool Ok() const { return ok_; }
  [[nodiscard]] bool Done() const { return rest_.empty(); }
  [[nodiscard]] size_t Position() const { return size_ - rest_.size(); }

  std::string_view Bytes(size_t count) {
    if (count > rest_.size()) {
      ok_ = false;
      rest_ = {};
      return {};
    }
    const std::string_view taken = rest_.substr(0, count);
    rest_.remove_prefix(count);
    return taken;
  }

  std::uint32_t Number() {
    std::uint32_t value = 0;
    const std::string_view bytes = Bytes(4);
    for (size_t index = bytes.size(); index > 0; --index) {
      value = (value << 8U) | static_cast<std::uint8_t>(bytes[index - 1]);
    }
    return value;
  }

  std::uint32_t Count(size_t smallest_item) {
    const std::uint32_t count = Number();
    if (count > rest_.size() / smallest_item) {
      ok_ = false;
      return 0;
    }
    return count;
  }

  std::string_view Text() { return Bytes(Number()); }

 private:
  std::string_view rest_;
  size_t size_;
  bool ok_ = true;
};

bool ReadLists(Reader& reader, std::vector<std::vector<std::uint32_t>>& lists,
               const std::vector<size_t>& sizes, std::vector<size_t>& totals,
               size_t max_entries) {
  lists.resize(reader.Count(4));
  totals.reserve(lists.size());
  for (std::vector<std::uint32_t>& list : lists) {
    list.resize(reader.Count(4));
    if (list.size() > max_entries) {
      return false;
    }
    size_t bytes = 0;
    for (std::uint32_t& entry : list) {
      entry = reader.Number();
      if (entry >= sizes.size() ||
          sizes[entry] > kMaxCompiledBodyBytes - bytes) {
        return false;
      }
      bytes += sizes[entry];
    }
    totals.push_back(bytes);
  }
  return true;
}

bool ReadFragments(Reader& reader, const SharedThemeData& shared,
                   std::vector<std::string_view>& fragments) {
  const std::string_view text(
      reinterpret_cast<const char*>(shared.fragments.data()),
      shared.fragments.size());
  const std::uint32_t count = reader.Count(4);
  fragments.reserve(count);
  for (std::uint32_t index = 0; index < count; ++index) {
    const std::uint32_t entry = reader.Number();
    if ((entry & kSharedFragment) == 0) {
      fragments.push_back(reader.Bytes(entry));
      continue;
    }
    const size_t place = entry & ~kSharedFragment;
    if (place >= shared.fragment_ends.size()) {
      return false;
    }
    const size_t begin = place == 0 ? 0 : shared.fragment_ends[place - 1];
    const size_t end = shared.fragment_ends[place];
    if (begin > end || end > text.size()) {
      return false;
    }
    fragments.push_back(text.substr(begin, end - begin));
  }
  return reader.Ok();
}

bool ReadBodies(Reader& reader, CompiledTheme& theme) {
  std::vector<size_t> fragments;
  fragments.reserve(theme.fragments.size());
  for (const std::string_view fragment : theme.fragments) {
    if (fragment.size() > kMaxCompiledBodyBytes) {
      return false;
    }
    fragments.push_back(fragment.size());
  }
  std::vector<size_t> chunks;
  std::vector<size_t> bodies;
  return ReadLists(reader, theme.chunks, fragments, chunks,
                   kMaxCompiledChunkFragments) &&
         ReadLists(reader, theme.bodies, chunks, bodies, kMaxCompiledBodyBytes);
}

bool ReadAxis(Reader& reader, std::vector<std::string_view>& values) {
  const std::uint32_t count = reader.Count(4);
  if (count == 0 || count > kMaxCompiledAxisValues) {
    return false;
  }
  values.reserve(count);
  for (std::uint32_t index = 0; index < count; ++index) {
    values.push_back(reader.Text());
  }
  return true;
}

bool ReadSettings(Reader& reader, size_t combinations,
                  std::vector<std::string_view>& settings) {
  if (reader.Count(4) != combinations) {
    return false;
  }
  settings.reserve(combinations);
  for (size_t index = 0; index < combinations; ++index) {
    settings.push_back(reader.Text());
  }
  return true;
}

size_t ChosenValue(const std::string& name, const DeclaredOption& option,
                   const std::map<std::string, std::string>& chosen) {
  const auto value = chosen.find(name);
  const std::string& wanted =
      value == chosen.end() ? option.default_value : value->second;
  return static_cast<size_t>(std::ranges::find(option.values, wanted) -
                             option.values.begin());
}

size_t CombinationIndex(const CompiledTheme& theme,
                        const std::map<std::string, std::string>& chosen) {
  size_t index = 0;
  for (const auto& [name, option] : theme.options) {
    if (!theme.overlays.contains(name)) {
      index =
          (index * option.values.size()) + ChosenValue(name, option, chosen);
    }
  }
  return index;
}

bool ReadOption(Reader& reader, CompiledTheme& theme, size_t& declared,
                size_t& drawn) {
  const std::string name(reader.Text());
  DeclaredOption option;
  const std::uint32_t count = reader.Count(4);
  for (std::uint32_t index = 0; index < count; ++index) {
    option.values.emplace_back(reader.Text());
  }
  const std::uint32_t initial = reader.Number();
  const std::uint32_t settings_only = reader.Number();
  if (!reader.Ok() || initial >= option.values.size() || settings_only > 1 ||
      option.values.size() > kMaxOptionCombinations / declared ||
      (!theme.options.empty() && theme.options.rbegin()->first >= name)) {
    return false;
  }
  declared *= option.values.size();
  if (settings_only == 1) {
    std::vector<std::string_view>& overlays = theme.overlays[name];
    overlays.reserve(option.values.size());
    for (size_t index = 0; index < option.values.size(); ++index) {
      overlays.push_back(reader.Text());
    }
  } else {
    drawn *= option.values.size();
  }
  option.default_value = option.values[initial];
  theme.options.emplace(name, std::move(option));
  return reader.Ok();
}

constexpr size_t kSmallestLayout = 20;
constexpr size_t kSmallestSlot = 8;
constexpr size_t kSmallestRegion = 12;
constexpr size_t kSmallestRow = 4;
constexpr size_t kSmallestItem = 12;
constexpr size_t kSmallestText = 4;
constexpr size_t kSmallestDefault = 8;

std::vector<std::string> ReadTexts(Reader& reader) {
  std::vector<std::string> texts(reader.Count(kSmallestText));
  for (std::string& text : texts) {
    text = reader.Text();
  }
  return texts;
}

bool ReadItem(Reader& reader, LayoutItem& item) {
  const std::uint32_t kind = reader.Number();
  item.slot = reader.Text();
  const std::uint32_t grow = reader.Number();
  if (kind > static_cast<std::uint32_t>(LayoutItemKind::kSlot) || grow > 1) {
    return false;
  }
  item.kind = static_cast<LayoutItemKind>(kind);
  item.grow = grow == 1;
  return true;
}

bool ReadRegion(Reader& reader, LayoutRegion& region) {
  region.name = reader.Text();
  region.surface = reader.Text();
  region.rows.resize(reader.Count(kSmallestRow));
  for (LayoutRow& row : region.rows) {
    row.items.resize(reader.Count(kSmallestItem));
    for (LayoutItem& item : row.items) {
      if (!ReadItem(reader, item)) {
        return false;
      }
    }
  }
  return true;
}

bool ReadLayout(Reader& reader, ThemeLayout& layout) {
  layout.name = reader.Text();
  layout.classes = ReadTexts(reader);
  layout.slots.resize(reader.Count(kSmallestSlot));
  for (LayoutSlot& slot : layout.slots) {
    slot.name = reader.Text();
    slot.controls = ReadTexts(reader);
  }
  layout.rest = reader.Text();
  layout.regions.resize(reader.Count(kSmallestRegion));
  for (LayoutRegion& region : layout.regions) {
    if (!ReadRegion(reader, region)) {
      return false;
    }
  }
  return true;
}

bool ReadLayoutSet(Reader& reader, LayoutSet& set) {
  set.layouts.resize(reader.Count(kSmallestLayout));
  for (ThemeLayout& layout : set.layouts) {
    if (!ReadLayout(reader, layout)) {
      return false;
    }
  }
  const std::uint32_t defaults = reader.Count(kSmallestDefault);
  for (std::uint32_t index = 0; index < defaults; ++index) {
    const std::string layout_class(reader.Text());
    const std::string_view name = reader.Text();
    if (!set.defaults.empty() && set.defaults.rbegin()->first >= layout_class) {
      return false;
    }
    set.defaults.emplace(layout_class, name);
  }
  return true;
}

constexpr size_t kMaxTokenEntries = 1U << 16U;

ThemeColours ReadColours(std::string_view tokens_body) {
  ThemeColours colours;
  const absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
      tokens_body, {.max_nesting = base::JsonLimits{}.max_nesting,
                    .max_entries = kMaxTokenEntries});
  const base::JsonValue::Object* tokens =
      parsed.ok() ? AsObject(parsed->Find("tokens")) : nullptr;
  if (tokens == nullptr) {
    return colours;
  }
  for (const base::JsonMember& token : *tokens) {
    const std::string* type = AsString(token.value.Find("type"));
    const base::JsonValue* value = token.value.Find("value");
    if (type == nullptr || *type != "color" || value == nullptr) {
      continue;
    }
    const std::optional<double> red = AsNumber(value->Find("red"));
    const std::optional<double> green = AsNumber(value->Find("green"));
    const std::optional<double> blue = AsNumber(value->Find("blue"));
    const std::optional<double> alpha = AsNumber(value->Find("alpha"));
    if (red && green && blue && alpha) {
      colours.emplace(
          token.key,
          Rgba{.red = *red, .green = *green, .blue = *blue, .alpha = *alpha});
    }
  }
  return colours;
}

ThemeAmbientFilters ReadAmbientFilters(std::string_view surfaces_body) {
  ThemeAmbientFilters result;
  const absl::StatusOr<SurfaceSet> decoded =
      DecodeSurfacesSection(surfaces_body);
  if (!decoded.ok()) {
    return result;
  }
  for (const auto& [name, stack] : decoded->filters) {
    const PortFilterStack port = ToVideoFilterStack(stack);
    if (!port.blur_radius_px.has_value()) {
      result.emplace(name, port.filter);
    }
  }
  return result;
}

class CompiledFeed final : public ThemeFeed {
 public:
  CompiledFeed(CompiledTheme theme, std::map<std::string, std::string> chosen)
      : theme_(std::move(theme)),
        chosen_(std::move(chosen)),
        layouts_(std::move(theme_.layouts)) {
    bodies_.at(static_cast<size_t>(ThemeSection::kFonts)) = theme_.fonts;
    std::vector<std::string_view> overlays;
    for (const auto& [name, values] : theme_.overlays) {
      const std::string_view overlay =
          values.at(ChosenValue(name, theme_.options.at(name), chosen_));
      if (overlay != "{}") {
        overlays.push_back(overlay);
      }
    }
    if (!overlays.empty()) {
      overlaid_ = OverlaySettings(
          theme_.settings.at(CombinationIndex(theme_, chosen_)), overlays);
    }
  }

  bool Select(Palette palette, const Contexts& contexts,
              std::vector<Diagnostic>& diagnostics) override {
    const std::optional<size_t> index =
        CompiledVariantIndex(theme_, chosen_, palette, contexts);
    if (!index.has_value()) {
      Report(diagnostics, Severity::kError, "theme.context.density", "density",
             "", contexts.density + " is not a density of the compiled theme");
      return false;
    }
    Contexts shown = contexts;
    if (std::ranges::find(theme_.schemes, contexts.scheme) ==
        theme_.schemes.end()) {
      shown.scheme = theme_.schemes.front();
    }
    bodies_.at(static_cast<size_t>(ThemeSection::kPalette)) =
        ProjectPaletteSection(theme_.id, palette, shown, Chosen());
    const auto& variant = theme_.variants.at(*index);
    for (size_t stored = 0; stored < kCompiledSectionCount; ++stored) {
      if (selected_ &&
          theme_.variants.at(*selected_).at(stored) == variant.at(stored)) {
        continue;
      }
      std::string& body = bodies_.at(stored + 1);
      body = Assemble(variant.at(stored));
    }
    const std::optional<size_t> srgb =
        CompiledVariantIndex(theme_, chosen_, Palette::kSrgb, contexts);
    UpdateSrgbSection(ThemeSection::kTokens, *index, srgb, ReadColours,
                      colours_);
    UpdateSrgbSection(ThemeSection::kSurfaces, *index, srgb, ReadAmbientFilters,
                      filters_);
    selected_ = index;
    selected_srgb_ = srgb;
    return true;
  }

  [[nodiscard]] std::shared_ptr<const ThemeLayout> SelectLayout(
      std::string_view layout_class, std::string_view requested,
      std::vector<Diagnostic>& diagnostics) override {
    if (!layouts_.Select(layout_class, requested, diagnostics)) {
      return nullptr;
    }
    return layouts_.Current();
  }

  [[nodiscard]] const Contexts& DefaultContexts() const override {
    return defaults_;
  }

  [[nodiscard]] const SectionBodies& Bodies() const override { return bodies_; }

  [[nodiscard]] std::string_view Settings() const override {
    if (overlaid_) {
      return *overlaid_;
    }
    return theme_.settings.at(CombinationIndex(theme_, chosen_));
  }

  [[nodiscard]] const ThemeColours& SrgbColours() const override {
    return colours_;
  }

  [[nodiscard]] const ThemeAmbientFilters& AmbientFilters() const override {
    return filters_;
  }

 private:
  template <typename Read, typename Result>
  void UpdateSrgbSection(ThemeSection section, size_t selected_variant,
                         std::optional<size_t> srgb, Read read,
                         Result& result) {
    if (!srgb) {
      result = {};
      return;
    }
    const auto offset = static_cast<size_t>(section);
    const auto id = theme_.variants.at(*srgb).at(offset - 1);
    if (selected_srgb_ &&
        theme_.variants.at(*selected_srgb_).at(offset - 1) == id) {
      return;
    }
    if (theme_.variants.at(selected_variant).at(offset - 1) == id) {
      result = read(bodies_.at(offset));
    } else {
      result = read(Assemble(id));
    }
  }

  [[nodiscard]] std::string Assemble(std::uint32_t body) const {
    std::string text;
    for (const std::uint32_t chunk : theme_.bodies.at(body)) {
      for (const std::uint32_t fragment : theme_.chunks.at(chunk)) {
        text.append(theme_.fragments.at(fragment));
      }
    }
    return text;
  }

  [[nodiscard]] std::map<std::string, std::string> Chosen() const {
    std::map<std::string, std::string> all;
    for (const auto& [name, option] : theme_.options) {
      const auto value = chosen_.find(name);
      all.emplace(
          name, value == chosen_.end() ? option.default_value : value->second);
    }
    return all;
  }

  CompiledTheme theme_;
  std::map<std::string, std::string> chosen_;
  LayoutSelector layouts_;
  Contexts defaults_;
  SectionBodies bodies_;
  std::optional<std::string> overlaid_;
  std::optional<size_t> selected_;
  std::optional<size_t> selected_srgb_;
  ThemeColours colours_;
  ThemeAmbientFilters filters_;
};

}

std::optional<CompiledTheme> ReadCompiledTheme(
    std::span<const std::uint8_t> bytes, const SharedThemeData& shared) {
  Reader reader(bytes);
  if (reader.Bytes(kCompiledMagic.size()) != kCompiledMagic ||
      reader.Number() != kCompiledFormat ||
      reader.Number() != static_cast<std::uint32_t>(kProjectionSchema) ||
      reader.Number() != kResolvedSectionCount) {
    return std::nullopt;
  }
  const size_t fragments_at = reader.Number();
  const size_t structure_at = reader.Number();
  CompiledTheme theme;
  theme.id = reader.Text();
  size_t declared = 1;
  size_t combinations = 1;
  const std::uint32_t options = reader.Count(4);
  for (std::uint32_t index = 0; index < options; ++index) {
    if (!ReadOption(reader, theme, declared, combinations)) {
      return std::nullopt;
    }
  }
  if (!ReadAxis(reader, theme.schemes) || !ReadAxis(reader, theme.densities) ||
      !ReadSettings(reader, combinations, theme.settings) ||
      !ReadLayoutSet(reader, theme.layouts)) {
    return std::nullopt;
  }
  const std::string_view fonts = reader.Text();
  if (fonts.size() > kMaxCompiledBodyBytes) {
    return std::nullopt;
  }
  if (!fonts.empty()) {
    theme.fonts = fonts;
  }
  if (reader.Position() != fragments_at ||
      !ReadFragments(reader, shared, theme.fragments)) {
    return std::nullopt;
  }
  if (!shared.structure.empty()) {
    if (!reader.Done()) {
      return std::nullopt;
    }
    reader = Reader(shared.structure);
  } else if (reader.Position() != structure_at) {
    return std::nullopt;
  }
  if (!ReadBodies(reader, theme)) {
    return std::nullopt;
  }
  const std::uint32_t variants = reader.Count(4 * kCompiledSectionCount);
  if (variants != CompiledVariantCount(combinations, theme.schemes.size(),
                                       theme.densities.size())) {
    return std::nullopt;
  }
  theme.variants.resize(variants);
  for (auto& variant : theme.variants) {
    for (std::uint32_t& body : variant) {
      body = reader.Number();
      if (body >= theme.bodies.size()) {
        return std::nullopt;
      }
    }
  }
  if (!reader.Ok() || !reader.Done()) {
    return std::nullopt;
  }
  return theme;
}

std::optional<std::string> OverlaySettings(
    std::string_view settings, std::span<const std::string_view> overlays) {
  std::map<std::string, base::JsonValue> merged;
  const auto add = [&merged](std::string_view text) {
    absl::StatusOr<base::JsonValue> parsed =
        base::ParseJson(text, {.max_nesting = base::JsonLimits{}.max_nesting,
                               .max_entries = kMaxTokenEntries});
    auto* members = parsed.ok()
                        ? std::get_if<base::JsonValue::Object>(&parsed->value)
                        : nullptr;
    if (members == nullptr) {
      return false;
    }
    for (base::JsonMember& member : *members) {
      merged.insert_or_assign(std::move(member.key), std::move(member.value));
    }
    return true;
  };
  if (!add(settings) || !std::ranges::all_of(overlays, add)) {
    return std::nullopt;
  }
  base::JsonValue::Object members;
  members.reserve(merged.size());
  for (auto& [key, value] : merged) {
    members.push_back(base::JsonMember{.key = key, .value = std::move(value)});
  }
  absl::StatusOr<std::string> text = base::SerializeCanonicalJson(
      base::JsonValue{.value = std::move(members)});
  if (!text.ok()) {
    return std::nullopt;
  }
  return *std::move(text);
}

size_t CompiledVariantCount(size_t combinations, size_t schemes,
                            size_t densities) {
  constexpr size_t kBinaryAxes = 8;
  return combinations * kPalettes.size() * schemes * densities * kBinaryAxes;
}

std::optional<size_t> CompiledVariantIndex(
    const CompiledTheme& theme,
    const std::map<std::string, std::string>& chosen, Palette palette,
    const Contexts& contexts) {
  const auto density = std::ranges::find(theme.densities, contexts.density);
  if (density == theme.densities.end()) {
    return std::nullopt;
  }
  auto scheme = std::ranges::find(theme.schemes, contexts.scheme);
  if (scheme == theme.schemes.end()) {
    scheme = theme.schemes.begin();
  }
  size_t index = CombinationIndex(theme, chosen);
  const auto digit = [&index](size_t base, size_t value) {
    index = (index * base) + value;
  };
  digit(kPalettes.size(),
        static_cast<size_t>(std::ranges::find(kPalettes, palette) -
                            kPalettes.begin()));
  digit(theme.schemes.size(),
        static_cast<size_t>(scheme - theme.schemes.begin()));
  digit(2, contexts.high_contrast ? 1 : 0);
  digit(theme.densities.size(),
        static_cast<size_t>(density - theme.densities.begin()));
  digit(2, contexts.reduced_motion ? 1 : 0);
  digit(2, contexts.hdr ? 1 : 0);
  return index;
}

std::unique_ptr<ThemeFeed> OpenCompiledTheme(
    CompiledTheme theme, std::span<const std::string> entries, Palette palette,
    std::vector<Diagnostic>& diagnostics) {
  std::map<std::string, std::string> chosen;
  if (!ChooseOptions(theme.options, entries, chosen, diagnostics)) {
    return nullptr;
  }
  auto feed =
      std::make_unique<CompiledFeed>(std::move(theme), std::move(chosen));
  if (!feed->Select(palette, feed->DefaultContexts(), diagnostics)) {
    return nullptr;
  }
  return feed;
}

}
