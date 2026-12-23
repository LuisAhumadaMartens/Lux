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
#include "absl/strings/str_join.h"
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

const std::string* Text(const base::JsonValue* value) {
  return value == nullptr ? nullptr : std::get_if<std::string>(&value->value);
}

const base::JsonValue::Object& Members(const base::JsonValue* value) {
  static const base::JsonValue::Object kNone;
  const auto* object =
      value == nullptr ? nullptr
                       : std::get_if<base::JsonValue::Object>(&value->value);
  return object == nullptr ? kNone : *object;
}

const base::JsonValue::Array& Elements(const base::JsonValue* value) {
  static const base::JsonValue::Array kNone;
  const auto* array = value == nullptr
                          ? nullptr
                          : std::get_if<base::JsonValue::Array>(&value->value);
  return array == nullptr ? kNone : *array;
}

std::string DescribeRow(const base::JsonValue& row,
                        const base::JsonValue* slots) {
  std::vector<std::string> items;
  for (const base::JsonValue& item : Elements(&row)) {
    const std::string* name = Text(item.Find("item"));
    if (name == nullptr) {
      continue;
    }
    std::string described = *name;
    if (const std::string* slot = Text(item.Find("slot")); slot != nullptr) {
      described = absl::StrCat(
          *slot, "(", absl::StrJoin(StringMembers(slots->Find(*slot)), " "),
          ")");
    }
    if (item.Find("grow") != nullptr) {
      absl::StrAppend(&described, "*");
    }
    items.push_back(std::move(described));
  }
  return absl::StrJoin(items, ", ");
}

std::set<std::string> DescribeLayouts(const base::JsonValue& manifest) {
  std::set<std::string> lines;
  for (const auto& [name, layout] : Members(manifest.Find("layouts"))) {
    for (const auto& [region, content] : Members(layout.Find("regions"))) {
      std::vector<std::string> rows;
      for (const base::JsonValue& row : Elements(content.Find("rows"))) {
        rows.push_back(DescribeRow(row, layout.Find("slots")));
      }
      lines.insert(
          absl::StrCat(name, ".", region, ": ", absl::StrJoin(rows, " / ")));
    }
  }
  for (const auto& [layout_class, name] :
       Members(manifest.Find("layoutDefaults"))) {
    if (const std::string* text = Text(&name); text != nullptr) {
      lines.insert(absl::StrCat("default ", layout_class, ": ", *text));
    }
  }
  return lines;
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

TEST(OfficialThemesTest, EveryThemeServesEveryClassAndSchemeWithEveryIcon) {
  const Contract& contract = EmbeddedContract();
  for (const OfficialTheme& theme : LoadOfficialThemes()) {
    const base::JsonValue manifest = ParseText(theme.files.at("theme.json"));
    EXPECT_EQ(std::set<std::string>(theme.schemes.begin(), theme.schemes.end()),
              contract.schemes)
        << theme.folder;
    std::set<std::string> served;
    for (const auto& [name, layout] : Members(manifest.Find("layouts"))) {
      for (const std::string& layout_class :
           StringMembers(layout.Find("classes"))) {
        served.insert(layout_class);
      }
    }
    EXPECT_EQ(served, contract.layout_classes) << theme.folder;
    std::set<std::string> defaulted;
    for (const auto& [layout_class, name] :
         Members(manifest.Find("layoutDefaults"))) {
      defaulted.insert(layout_class);
    }
    EXPECT_EQ(defaulted, contract.layout_classes) << theme.folder;
    std::set<std::string> icons;
    for (const auto& [name, path] : Members(manifest.Find("icons"))) {
      icons.insert(name);
    }
    EXPECT_EQ(icons, contract.replaceable_icons) << theme.folder;
  }
}

TEST(OfficialThemesTest, LayoutsKeepThePrototypeRowStructures) {
  const std::map<std::string, std::set<std::string>> expected = {
      {"classic",
       {("two_row.bottom: progress* / leading(play_pause mute volume live), "
         "time_primary, spacer*, trailing(settings fullscreen)"),
        "two_row_tv.top: title",
        ("two_row_tv.bottom: progress* / leading(play_pause live), "
         "time_primary, spacer*, trailing(settings)"),
        "default desktop: two_row", "default mobile: two_row",
        "default tv: two_row_tv"}},
      {"inline",
       {("inline.bottom: leading(play_pause mute volume live), time_primary, "
         "progress*, time_secondary, trailing(settings fullscreen)"),
        "default desktop: inline", "default mobile: inline",
        "default tv: inline"}},
      {"edge",
       {("edge.bottom: leading(play_pause mute volume live), spacer*, "
         "time_secondary, trailing(settings fullscreen)"),
        "edge.edge: progress*",
        ("hybrid.top: title, spacer*, "
         "top_trailing(settings)"),
        "hybrid.centre: centre(play_pause)",
        ("hybrid.bottom: leading(live), spacer*, time_secondary, "
         "trailing(mute fullscreen)"),
        "hybrid.edge: progress*", "default desktop: edge",
        "default mobile: hybrid", "default tv: edge"}}};
  std::size_t checked = 0;
  for (const OfficialTheme& theme : LoadOfficialThemes()) {
    const auto structure = expected.find(theme.folder);
    if (structure == expected.end()) {
      continue;
    }
    ++checked;
    EXPECT_EQ(DescribeLayouts(ParseText(theme.files.at("theme.json"))),
              structure->second)
        << theme.folder;
  }
  EXPECT_EQ(checked, expected.size());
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

}
}
