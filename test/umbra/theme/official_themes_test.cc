#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <map>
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
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "theme_test_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/folder.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/manifest.h"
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

LayoutSet PrototypeLayouts(std::string_view example) {
  const std::filesystem::path path = std::filesystem::path(LUX_THEME_FIXTURES) /
                                     (std::string(example) + ".theme.json");
  const base::JsonValue manifest = ParseText(ReadText(path));
  const auto* members = std::get_if<base::JsonValue::Object>(&manifest.value);
  EXPECT_NE(members, nullptr) << path;
  return members == nullptr ? LayoutSet()
                            : ReadLayouts(*members, EmbeddedContract());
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

TEST(OfficialThemesTest, AFocusRingLostAgainstASurfaceFailsInEveryContext) {
  for (const OfficialTheme& theme : LoadOfficialThemes()) {
    const std::unique_ptr<ThemeResolver> resolver = CreateResolver(theme);
    ASSERT_NE(resolver, nullptr);
    for (const Contexts& context : EveryContext(theme)) {
      for (const std::string_view surface :
           {"color.surface.base", "color.surface.elevated"}) {
        std::vector<Diagnostic> diagnostics;
        const std::shared_ptr<const ResolvedTheme> resolved = resolver->Resolve(
            Selection{
                .contexts = context,
                .options = {},
                .token_overrides = {{"player.focus.ring",
                                     absl::StrCat("\"{", surface, "}\"")}},
                .palette = Palette::kSrgb},
            diagnostics);
        EXPECT_EQ(resolved, nullptr)
            << theme.folder << ", " << surface << ", scheme " << context.scheme;
        EXPECT_TRUE(std::ranges::any_of(
            diagnostics,
            [&](const Diagnostic& diagnostic) {
              return diagnostic.rule == "theme.contrast.error" &&
                     absl::StrContains(
                         diagnostic.message,
                         absl::StrCat("player.focus.ring on ", surface));
            }))
            << theme.folder << ", " << surface << "\n"
            << Describe(diagnostics);
      }
    }
  }
}

TEST(OfficialThemesTest, EveryThemeServesEveryClassAndSchemeWithEveryIcon) {
  const Contract& contract = EmbeddedContract();
  for (const OfficialTheme& theme : LoadOfficialThemes()) {
    EXPECT_FALSE(theme.schemes.empty()) << theme.folder;
    EXPECT_TRUE(std::ranges::all_of(theme.schemes,
                                    [&](const std::string& scheme) {
                                      return contract.schemes.contains(scheme);
                                    }))
        << theme.folder;
    const std::unique_ptr<ThemeResolver> resolver = CreateResolver(theme);
    ASSERT_NE(resolver, nullptr);
    std::set<std::string> served;
    for (const ThemeLayout& layout : resolver->Layouts().layouts) {
      served.insert(layout.classes.begin(), layout.classes.end());
    }
    EXPECT_EQ(served, contract.layout_classes) << theme.folder;
    std::set<std::string> defaulted;
    for (const auto& [layout_class, name] : resolver->Layouts().defaults) {
      defaulted.insert(layout_class);
    }
    EXPECT_EQ(defaulted, contract.layout_classes) << theme.folder;
    std::vector<Diagnostic> diagnostics;
    EXPECT_TRUE(ValidateTheme(theme.files, contract,
                              ValidationOptions{.official = true}, diagnostics))
        << theme.folder << "\n"
        << Describe(diagnostics);
    const std::shared_ptr<const ResolvedTheme> resolved =
        resolver->Resolve(Selection{}, diagnostics);
    ASSERT_NE(resolved, nullptr) << Describe(diagnostics);
    ASSERT_NE(resolved->icons, nullptr);
    EXPECT_EQ(resolved->icons->size(), contract.replaceable_icons.size())
        << theme.folder;
    for (const std::string& icon : contract.replaceable_icons) {
      EXPECT_TRUE(resolved->icons->contains(icon))
          << theme.folder << " " << icon;
    }
  }
}

TEST(OfficialThemesTest, LayoutsKeepThePrototypeRowsAndItems) {
  const std::map<std::string, std::string> examples = {
      {"classic", "slate"}, {"inline", "thread"}, {"edge", "harbour"}};
  std::size_t checked = 0;
  for (const OfficialTheme& theme : LoadOfficialThemes()) {
    const auto example = examples.find(theme.folder);
    if (example == examples.end()) {
      continue;
    }
    ++checked;
    const std::unique_ptr<ThemeResolver> resolver = CreateResolver(theme);
    ASSERT_NE(resolver, nullptr);
    EXPECT_EQ(std::set<std::string>(theme.schemes.begin(), theme.schemes.end()),
              EmbeddedContract().schemes)
        << theme.folder;
    const LayoutSet expected = PrototypeLayouts(example->second);
    ASSERT_FALSE(expected.layouts.empty()) << example->second;
    EXPECT_EQ(resolver->Layouts().layouts, expected.layouts) << theme.folder;
    EXPECT_EQ(resolver->Layouts().defaults, expected.defaults) << theme.folder;
  }
  EXPECT_EQ(checked, examples.size());
}

TEST(OfficialThemesTest, TheEdgeAccentOptionRecoloursThePlayedTrack) {
  for (const OfficialTheme& theme : LoadOfficialThemes()) {
    if (theme.folder != "edge") {
      continue;
    }
    const std::unique_ptr<ThemeResolver> resolver = CreateResolver(theme);
    ASSERT_NE(resolver, nullptr);
    std::vector<Diagnostic> diagnostics;
    const std::shared_ptr<const ResolvedTheme> blue =
        resolver->Resolve(Selection{}, diagnostics);
    const std::shared_ptr<const ResolvedTheme> amber =
        resolver->Resolve(Selection{.contexts = {},
                                    .options = {"accent=amber"},
                                    .token_overrides = {},
                                    .palette = Palette::kSrgb},
                          diagnostics);
    ASSERT_NE(blue, nullptr) << Describe(diagnostics);
    ASSERT_NE(amber, nullptr) << Describe(diagnostics);
    const std::vector<Rgba>& before =
        blue->tokens.at("color.accent.played").colours;
    const std::vector<Rgba>& after =
        amber->tokens.at("color.accent.played").colours;
    ASSERT_EQ(before.size(), 1U);
    ASSERT_EQ(after.size(), 1U);
    EXPECT_GT(before.front().blue, before.front().red);
    EXPECT_GT(after.front().red, after.front().blue);
    return;
  }
  FAIL() << "the edge theme is not listed";
}

std::map<std::string, std::string> SettingText(const ResolvedTheme& theme) {
  std::map<std::string, std::string> text;
  for (const auto& [key, value] : theme.settings) {
    const absl::StatusOr<std::string> written = SerializeCanonicalJson(value);
    EXPECT_TRUE(written.ok()) << written.status();
    text[key] = written.value_or("");
  }
  return text;
}

std::map<std::string, std::string> SettingsWith(
    const ThemeResolver& resolver, const std::vector<std::string>& options) {
  std::vector<Diagnostic> diagnostics;
  const std::shared_ptr<const ResolvedTheme> resolved =
      resolver.Resolve(Selection{.contexts = {},
                                 .options = options,
                                 .token_overrides = {},
                                 .palette = Palette::kSrgb},
                       diagnostics);
  EXPECT_NE(resolved, nullptr) << Describe(diagnostics);
  return resolved == nullptr ? std::map<std::string, std::string>()
                             : SettingText(*resolved);
}

TEST(OfficialThemesTest, EveryThemeKeepsItsLookUntilAnAppChoosesAnOption) {
  const std::vector<OfficialTheme> themes = LoadOfficialThemes();
  ASSERT_FALSE(themes.empty());
  for (const OfficialTheme& theme : themes) {
    SCOPED_TRACE(theme.folder);
    const std::unique_ptr<ThemeResolver> resolver = CreateResolver(theme);
    ASSERT_NE(resolver, nullptr);
    const std::map<std::string, std::string> look = SettingsWith(*resolver, {});
    EXPECT_EQ(SettingsWith(*resolver, {"controls=theme", "fill=theme"}), look);
    ASSERT_TRUE(look.contains("ui.controls.auto_hide_ms"));
    EXPECT_NE(look.at("ui.controls.auto_hide_ms"), "0");

    std::map<std::string, std::string> kept = look;
    kept["ui.controls.auto_hide_ms"] = "0";
    kept["ui.controls.auto_hide_touch_ms"] = "0";
    kept["ui.controls.auto_hide_tv_ms"] = "0";
    EXPECT_EQ(SettingsWith(*resolver, {"controls=always"}), kept);

    std::map<std::string, std::string> ambient = look;
    ambient["ui.video.fill.mode"] = "\"ambient\"";
    EXPECT_EQ(SettingsWith(*resolver, {"fill=ambient"}), ambient);
  }
}

}
}
