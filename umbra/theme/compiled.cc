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

class CompiledFeed final : public ThemeFeed {
 public:
  CompiledFeed(CompiledTheme theme, std::map<std::string, std::string> chosen)
      : theme_(std::move(theme)), chosen_(std::move(chosen)) {}

  bool SelectPalette(
      Palette palette,
      [[maybe_unused]] std::vector<Diagnostic>& diagnostics) override {
    Show(palette);
    return true;
  }

  void Show(Palette palette) {
    const auto& variant = theme_.variants.at(
        CompiledVariantIndex(theme_.options, chosen_, palette));
    for (size_t section = 0; section < kThemeSectionCount; ++section) {
      bodies_.at(section) = theme_.texts.at(variant.at(section));
    }
  }

  [[nodiscard]] const SectionBodies& Bodies() const override { return bodies_; }

 private:
  CompiledTheme theme_;
  std::map<std::string, std::string> chosen_;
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
  const std::uint32_t texts = reader.Count(4);
  theme.texts.reserve(texts);
  for (std::uint32_t index = 0; index < texts; ++index) {
    theme.texts.push_back(reader.Text());
  }
  const std::uint32_t variants = reader.Count(4 * kThemeSectionCount);
  if (variants != combinations * kPalettes.size()) {
    return std::nullopt;
  }
  theme.variants.resize(variants);
  for (auto& variant : theme.variants) {
    for (std::uint32_t& text : variant) {
      text = reader.Number();
      if (text >= theme.texts.size()) {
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
                            Palette palette) {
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
  return (combination * kPalettes.size()) + static_cast<size_t>(position);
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
  feed->Show(palette);
  return feed;
}

}
