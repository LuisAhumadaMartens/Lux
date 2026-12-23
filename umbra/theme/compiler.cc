#include "umbra/theme/compiler.h"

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
#include "umbra/theme/feed.h"
#include "umbra/theme/options.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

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

class Texts {
 public:
  size_t Index(const std::string& text) {
    const auto [found, added] = indices_.try_emplace(text, ordered_.size());
    if (added) {
      ordered_.push_back(text);
    }
    return found->second;
  }

  [[nodiscard]] const std::vector<std::string>& Ordered() const {
    return ordered_;
  }

 private:
  std::map<std::string, size_t> indices_;
  std::vector<std::string> ordered_;
};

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
                                        std::vector<Diagnostic>& diagnostics) {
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
  std::string id;
  Texts texts;
  std::vector<size_t> variants;
  for (size_t combination = 0; combination < *combinations; ++combination) {
    for (const Palette palette : kPalettes) {
      Selection selection;
      selection.options = Entries(declared, combination);
      selection.palette = palette;
      const std::shared_ptr<const ResolvedTheme> theme =
          resolver.Resolve(selection, diagnostics);
      if (theme == nullptr) {
        return std::nullopt;
      }
      id = theme->id;
      for (const std::string& body : ProjectTheme(*theme)) {
        variants.push_back(texts.Index(body));
      }
    }
  }
  std::string output(kCompiledMagic);
  AppendNumber(output, kCompiledFormat);
  AppendNumber(output, static_cast<size_t>(kProjectionSchema));
  AppendNumber(output, kThemeSectionCount);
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
  AppendNumber(output, texts.Ordered().size());
  for (const std::string& text : texts.Ordered()) {
    AppendText(output, text);
  }
  AppendNumber(output, variants.size() / kThemeSectionCount);
  for (const size_t text : variants) {
    AppendNumber(output, text);
  }
  return output;
}

}
