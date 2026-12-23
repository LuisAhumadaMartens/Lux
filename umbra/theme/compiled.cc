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

#include "umbra/theme/colour.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/options.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {

namespace {

class Reader {
 public:
  explicit Reader(std::span<const std::uint8_t> bytes)
      : rest_(reinterpret_cast<const char*>(bytes.data()), bytes.size()) {}

  [[nodiscard]] bool Ok() const { return ok_; }
  [[nodiscard]] bool Done() const { return rest_.empty(); }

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
  bool ok_ = true;
};

bool ReadBodies(Reader& reader, CompiledTheme& theme) {
  theme.bodies.resize(reader.Count(4));
  for (std::vector<std::uint32_t>& body : theme.bodies) {
    body.resize(reader.Count(4));
    size_t bytes = 0;
    for (std::uint32_t& fragment : body) {
      fragment = reader.Number();
      if (fragment >= theme.fragments.size() ||
          theme.fragments[fragment].size() > kMaxCompiledBodyBytes - bytes) {
        return false;
      }
      bytes += theme.fragments[fragment].size();
    }
  }
  return true;
}

bool ReadOption(Reader& reader, OptionDeclarations& options,
                size_t& combinations) {
  const std::string name(reader.Text());
  DeclaredOption option;
  const std::uint32_t count = reader.Count(4);
  for (std::uint32_t index = 0; index < count; ++index) {
    option.values.emplace_back(reader.Text());
  }
  const std::uint32_t initial = reader.Number();
  if (!reader.Ok() || initial >= option.values.size() ||
      option.values.size() > kMaxOptionCombinations / combinations ||
      (!options.empty() && options.rbegin()->first >= name)) {
    return false;
  }
  combinations *= option.values.size();
  option.default_value = option.values[initial];
  options.emplace(name, std::move(option));
  return true;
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

class CompiledFeed final : public ThemeFeed {
 public:
  CompiledFeed(CompiledTheme theme, std::map<std::string, std::string> chosen)
      : theme_(std::move(theme)), chosen_(std::move(chosen)) {}

  bool SelectPalette(
      Palette palette,
      [[maybe_unused]] std::vector<Diagnostic>& diagnostics) override {
    palette_ = palette;
    Show();
    return true;
  }

  bool SelectContexts(
      const FeedContexts& contexts,
      [[maybe_unused]] std::vector<Diagnostic>& diagnostics) override {
    contexts_ = contexts;
    Show();
    return true;
  }

  void Show() {
    const auto& variant = theme_.variants.at(
        CompiledVariantIndex(theme_.options, chosen_, palette_, contexts_));
    for (size_t section = 0; section < kThemeSectionCount; ++section) {
      std::string& body = bodies_.at(section);
      body.clear();
      for (const std::uint32_t fragment :
           theme_.bodies.at(variant.at(section))) {
        body.append(theme_.fragments.at(fragment));
      }
    }
  }

  [[nodiscard]] const SectionBodies& Bodies() const override { return bodies_; }

  [[nodiscard]] const LayoutSet& Layouts() const override {
    return theme_.layouts;
  }

 private:
  CompiledTheme theme_;
  std::map<std::string, std::string> chosen_;
  Palette palette_ = Palette::kSrgb;
  FeedContexts contexts_;
  SectionBodies bodies_;
};

}

std::optional<CompiledTheme> ReadCompiledTheme(
    std::span<const std::uint8_t> bytes) {
  Reader reader(bytes);
  if (reader.Bytes(kCompiledMagic.size()) != kCompiledMagic ||
      reader.Number() != kCompiledFormat ||
      reader.Number() != static_cast<std::uint32_t>(kProjectionSchema) ||
      reader.Number() != kThemeSectionCount) {
    return std::nullopt;
  }
  CompiledTheme theme;
  theme.id = reader.Text();
  size_t combinations = 1;
  const std::uint32_t options = reader.Count(4);
  for (std::uint32_t index = 0; index < options; ++index) {
    if (!ReadOption(reader, theme.options, combinations)) {
      return std::nullopt;
    }
  }
  if (!ReadLayoutSet(reader, theme.layouts)) {
    return std::nullopt;
  }
  const std::uint32_t fragments = reader.Count(4);
  theme.fragments.reserve(fragments);
  for (std::uint32_t index = 0; index < fragments; ++index) {
    theme.fragments.push_back(reader.Text());
  }
  if (!ReadBodies(reader, theme)) {
    return std::nullopt;
  }
  const std::uint32_t variants = reader.Count(4 * kThemeSectionCount);
  if (variants != combinations * kPalettes.size() * kCompiledContexts.size()) {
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

size_t CompiledVariantIndex(const OptionDeclarations& declared,
                            const std::map<std::string, std::string>& chosen,
                            Palette palette, const FeedContexts& contexts) {
  size_t combination = 0;
  for (const auto& [name, option] : declared) {
    const auto value = chosen.find(name);
    const std::string& wanted =
        value == chosen.end() ? option.default_value : value->second;
    const auto found = std::ranges::find(option.values, wanted);
    combination = (combination * option.values.size()) +
                  static_cast<size_t>(found - option.values.begin());
  }
  const auto position = std::ranges::distance(
      kPalettes.begin(), std::ranges::find(kPalettes, palette));
  const auto context =
      std::ranges::distance(kCompiledContexts.begin(),
                            std::ranges::find(kCompiledContexts, contexts));
  const size_t painted =
      (combination * kPalettes.size()) + static_cast<size_t>(position);
  return (painted * kCompiledContexts.size()) + static_cast<size_t>(context);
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
  static_cast<void>(feed->SelectPalette(palette, diagnostics));
  return feed;
}

}
