#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using testing_support::Describe;

struct OfficialTheme {
  std::string folder;
  ThemeFiles files;
  std::vector<std::string> schemes;
};

std::string ReadText(const std::filesystem::path& path) {
  const std::ifstream stream(path, std::ios::binary);
  std::ostringstream content;
  content << stream.rdbuf();
  return content.str();
}

base::JsonValue ParseText(const std::string& text) {
  absl::StatusOr<base::JsonValue> parsed = base::ParseJson(
      text, base::JsonLimits{.max_nesting = 32, .max_entries = 100000});
  EXPECT_TRUE(parsed.ok()) << parsed.status();
  return parsed.ok() ? *std::move(parsed) : base::JsonValue();
}

std::vector<std::string> StringMembers(const base::JsonValue* value) {
  std::vector<std::string> strings;
  const auto* array = value == nullptr
                          ? nullptr
                          : std::get_if<base::JsonValue::Array>(&value->value);
  if (array == nullptr) {
    return strings;
  }
  for (const base::JsonValue& entry : *array) {
    if (const auto* text = std::get_if<std::string>(&entry.value)) {
      strings.push_back(*text);
    }
  }
  return strings;
}

std::vector<OfficialTheme> LoadOfficialThemes() {
  std::vector<OfficialTheme> themes;
  const std::filesystem::path root(LUX_OFFICIAL_THEMES);
  const base::JsonValue index = ParseText(ReadText(root / "index.json"));
  const base::JsonValue* listed = index.Find("themes");
  const auto* entries =
      listed == nullptr ? nullptr
                        : std::get_if<base::JsonValue::Array>(&listed->value);
  if (entries == nullptr) {
    return themes;
  }
  for (const base::JsonValue& entry : *entries) {
    const base::JsonValue* path = entry.Find("path");
    const auto* folder =
        path == nullptr ? nullptr : std::get_if<std::string>(&path->value);
    if (folder == nullptr) {
      continue;
    }
    std::vector<Diagnostic> diagnostics;
    std::optional<ThemeFiles> files = ReadFolder(root / *folder, diagnostics);
    EXPECT_TRUE(files.has_value()) << *folder << "\n" << Describe(diagnostics);
    if (!files.has_value()) {
      continue;
    }
    const base::JsonValue manifest = ParseText(files->at("theme.json"));
    std::vector<std::string> schemes = StringMembers(manifest.Find("schemes"));
    if (schemes.empty()) {
      const std::set<std::string>& all = EmbeddedContract().schemes;
      schemes.assign(all.begin(), all.end());
    }
    themes.push_back(OfficialTheme{
        .folder = *folder, .files = *std::move(files), .schemes = schemes});
  }
  return themes;
}

std::vector<Contexts> EveryContext(const OfficialTheme& theme) {
  const Contract& contract = EmbeddedContract();
  const std::set<std::string>& densities =
      contract.token_contexts.at("density");
  std::vector<Contexts> all;
  for (const std::string& scheme : theme.schemes) {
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

std::unique_ptr<ThemeResolver> CreateResolver(const OfficialTheme& theme) {
  std::vector<Diagnostic> diagnostics;
  std::unique_ptr<ThemeResolver> resolver =
      ThemeResolver::Create(theme.files, EmbeddedContract(), diagnostics);
  EXPECT_NE(resolver, nullptr) << theme.folder << "\n" << Describe(diagnostics);
  return resolver;
}

bool HasErrorFor(const std::vector<Diagnostic>& diagnostics,
                 std::string_view palette) {
  return std::ranges::any_of(diagnostics, [&](const Diagnostic& diagnostic) {
    return diagnostic.rule == "theme.contrast.error" &&
           absl::StrContains(diagnostic.message,
                             std::string(palette) + " palette");
  });
}

TEST(OfficialThemesTest, TheIndexListsAtLeastTheDefaultTheme) {
  const std::vector<OfficialTheme> themes = LoadOfficialThemes();
  ASSERT_FALSE(themes.empty());
  EXPECT_EQ(themes.front().folder, "classic");
}

TEST(OfficialThemesTest, EveryThemePassesEveryPairInEveryContextAndPalette) {
  const std::vector<OfficialTheme> themes = LoadOfficialThemes();
  ASSERT_FALSE(themes.empty());
  for (const OfficialTheme& theme : themes) {
    const std::unique_ptr<ThemeResolver> resolver = CreateResolver(theme);
    ASSERT_NE(resolver, nullptr);
    const std::vector<Contexts> contexts = EveryContext(theme);
    ASSERT_FALSE(contexts.empty());
    for (const Contexts& context : contexts) {
      for (const Palette palette : kPalettes) {
        std::vector<Diagnostic> diagnostics;
        const std::shared_ptr<const ResolvedTheme> resolved =
            resolver->Resolve(Selection{.contexts = context,
                                        .options = {},
                                        .token_overrides = {},
                                        .palette = palette},
                              diagnostics);
        EXPECT_NE(resolved, nullptr)
            << theme.folder << ", " << PaletteName(palette) << ", scheme "
            << context.scheme << ", density " << context.density << "\n"
            << Describe(diagnostics);
        const bool errors =
            std::ranges::any_of(diagnostics, [](const Diagnostic& diagnostic) {
              return diagnostic.severity == Severity::kError;
            });
        EXPECT_FALSE(errors) << theme.folder << "\n" << Describe(diagnostics);
      }
    }
  }
}

TEST(OfficialThemesTest, ABrokenPairFailsInEveryContextAndEveryPalette) {
  const std::vector<OfficialTheme> themes = LoadOfficialThemes();
  ASSERT_FALSE(themes.empty());
  for (const OfficialTheme& theme : themes) {
    const std::unique_ptr<ThemeResolver> resolver = CreateResolver(theme);
    ASSERT_NE(resolver, nullptr);
    for (const Contexts& context : EveryContext(theme)) {
      std::vector<Diagnostic> diagnostics;
      const std::shared_ptr<const ResolvedTheme> resolved = resolver->Resolve(
          Selection{.contexts = context,
                    .options = {},
                    .token_overrides = {{"color.text.primary", "\"#808080\""},
                                        {"color.surface.base", "\"#808080\""}},
                    .palette = Palette::kSrgb},
          diagnostics);
      EXPECT_EQ(resolved, nullptr)
          << theme.folder << ", scheme " << context.scheme << ", density "
          << context.density;
      for (const std::string_view palette :
           {"sRGB", "Display P3", "Rec. 2020"}) {
        EXPECT_TRUE(HasErrorFor(diagnostics, palette))
            << theme.folder << ", " << palette << "\n"
            << Describe(diagnostics);
      }
    }
  }
}

}
}
