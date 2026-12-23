#include "umbra/theme/projection.h"

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "theme_test_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using manifest_testing::FilesFor;
using manifest_testing::ReadText;
using testing_support::Describe;

using Json = base::JsonValue;

std::map<std::string, std::string> PassingColours() {
  const auto quote = [](const char* hex) {
    return std::string("\"") + hex + "\"";
  };
  return {
      {"color.surface.base", quote("#101010")},
      {"color.surface.elevated", quote("#1c1c1c")},
      {"color.text.primary", quote("#ffffff")},
      {"color.text.secondary", quote("#d0d0d0")},
      {"color.control.background", quote("#202020")},
      {"color.control.foreground", quote("#ffffff")},
      {"color.control.hover", quote("#303030")},
      {"color.control.pressed", quote("#101010")},
      {"color.control.disabled", quote("#404040")},
      {"color.text.disabled", quote("#808080")},
      {"color.focus.ring", quote("#80c0ff")},
      {"color.accent.played",
       R"({"colorSpace":"display-p3","components":[0.2,0.8,0.4]})"},
      {"elevation.panel",
       R"([{"color":{"colorSpace":"srgb","components":[0,0,0],"alpha":0.5},)"
       R"("offsetX":{"value":0,"unit":"px"},"offsetY":{"value":2,"unit":"px"},)"
       R"("blur":{"value":0.25,"unit":"rem"},"spread":{"value":0,"unit":"px"},)"
       R"("inset":true},)"
       R"({"color":"{color.text.primary}",)"
       R"("offsetX":{"value":0,"unit":"px"},"offsetY":{"value":1,"unit":"px"},)"
       R"("blur":{"value":1,"unit":"px"},"spread":{"value":0,"unit":"px"}}])"}};
}

Json Parsed(const std::string& text) {
  absl::StatusOr<Json> parsed = base::ParseJson(text, base::JsonLimits{});
  EXPECT_TRUE(parsed.ok()) << text;
  return parsed.ok() ? *std::move(parsed) : Json{};
}

std::string StringOf(const Json* value) {
  const auto* text =
      value == nullptr ? nullptr : std::get_if<std::string>(&value->value);
  EXPECT_NE(text, nullptr);
  return text == nullptr ? std::string() : *text;
}

double NumberOf(const Json* value) {
  const auto* number =
      value == nullptr ? nullptr : std::get_if<base::JsonNumber>(&value->value);
  EXPECT_NE(number, nullptr);
  return number == nullptr ? 0 : number->AsDouble().value_or(0);
}

const Json::Array& ArrayOf(const Json* value) {
  static const Json::Array kNone;
  const auto* array =
      value == nullptr ? nullptr : std::get_if<Json::Array>(&value->value);
  EXPECT_NE(array, nullptr);
  return array == nullptr ? kNone : *array;
}

class ProjectionTest : public testing::Test {
 protected:
  void SetUp() override {
    contract_ = EmbeddedContract();
    manifest_ =
        ReadText(std::string(LUX_THEME_FIXTURES) + "/harbour.theme.json");
  }

  [[nodiscard]] ThemeFiles Files() const {
    return FilesFor(manifest_, contract_, PassingColours());
  }

  std::unique_ptr<ThemeResolver> Create() {
    std::vector<Diagnostic> diagnostics;
    std::unique_ptr<ThemeResolver> resolver =
        ThemeResolver::Create(Files(), contract_, diagnostics);
    EXPECT_NE(resolver, nullptr) << Describe(diagnostics);
    return resolver;
  }

  std::shared_ptr<const ResolvedTheme> Resolve(const Selection& selection) {
    const std::unique_ptr<ThemeResolver> resolver = Create();
    EXPECT_NE(resolver, nullptr);
    std::vector<Diagnostic> diagnostics;
    std::shared_ptr<const ResolvedTheme> theme =
        resolver->Resolve(selection, diagnostics);
    EXPECT_NE(theme, nullptr) << Describe(diagnostics);
    return theme;
  }

  Json Tokens(const Selection& selection) {
    const std::shared_ptr<const ResolvedTheme> theme = Resolve(selection);
    return Parsed(ProjectSection(*theme, ThemeSection::kTokens));
  }

  Contract contract_;
  std::string manifest_;
};

TEST_F(ProjectionTest, NamesEverySectionAndPalette) {
  EXPECT_EQ(ThemeSectionName(ThemeSection::kPalette), "theme_palette");
  EXPECT_EQ(ThemeSectionName(ThemeSection::kTokens), "theme_tokens");
  EXPECT_EQ(ThemeSectionName(ThemeSection::kIcons), "theme_icons");
  EXPECT_EQ(PaletteIdentifier(Palette::kSrgb), "srgb");
  EXPECT_EQ(PaletteIdentifier(Palette::kDisplayP3), "display-p3");
  EXPECT_EQ(PaletteIdentifier(Palette::kRec2020), "rec2020");
  EXPECT_EQ(kThemeSections.size(), kThemeSectionCount);
}

TEST_F(ProjectionTest, WrapsABodyBehindItsVersionAndSchema) {
  EXPECT_EQ(WrapSection(7, "{}"), R"({"version":7,"schema":1})");
  EXPECT_EQ(WrapSection(12, R"({"a":1})"),
            R"({"version":12,"schema":1,"a":1})");
}

TEST_F(ProjectionTest, ProjectsTheSameThemeToTheSameBytes) {
  const std::shared_ptr<const ResolvedTheme> first = Resolve(Selection{});
  const std::shared_ptr<const ResolvedTheme> second = Resolve(Selection{});
  EXPECT_EQ(ProjectTheme(*first), ProjectTheme(*second));
  for (const std::string& body : ProjectTheme(*first)) {
    EXPECT_EQ(body.find('\n'), std::string::npos);
    EXPECT_EQ(body.front(), '{');
    EXPECT_EQ(body.back(), '}');
  }
}

TEST_F(ProjectionTest, EmitsResolvedColoursOfTheSelectedPaletteOnly) {
  const Selection srgb;
  Selection wide;
  wide.palette = Palette::kDisplayP3;
  const Json narrow_tokens = Tokens(srgb);
  const Json wide_tokens = Tokens(wide);
  const Json* narrow =
      narrow_tokens.Find("tokens")->Find("color.accent.played");
  const Json* wider = wide_tokens.Find("tokens")->Find("color.accent.played");
  EXPECT_EQ(StringOf(narrow->Find("type")), "color");
  EXPECT_EQ(StringOf(narrow->Find("value")->Find("space")), "srgb");
  EXPECT_NEAR(NumberOf(narrow->Find("value")->Find("green")), 0.80323, 1.5e-5);
  EXPECT_EQ(StringOf(wider->Find("value")->Find("space")), "display-p3");
  EXPECT_EQ(NumberOf(wider->Find("value")->Find("red")), 0.2);
  EXPECT_EQ(NumberOf(wider->Find("value")->Find("green")), 0.8);
  EXPECT_EQ(NumberOf(wider->Find("value")->Find("blue")), 0.4);
  EXPECT_EQ(NumberOf(wider->Find("value")->Find("alpha")), 1);
  EXPECT_EQ(StringOf(wide_tokens.Find("palette")), "display-p3");
}

TEST_F(ProjectionTest, TheTokenSectionNeverCarriesAuthoredColourSyntax) {
  for (const Palette palette : kPalettes) {
    Selection selection;
    selection.palette = palette;
    const std::string text =
        ProjectSection(*Resolve(selection), ThemeSection::kTokens);
    EXPECT_FALSE(absl::StrContains(text, "colorSpace"));
    EXPECT_FALSE(absl::StrContains(text, "components"));
    EXPECT_FALSE(absl::StrContains(text, "oklch"));
    EXPECT_FALSE(absl::StrContains(text, "{color."));
  }
}

TEST_F(ProjectionTest, ProjectsEveryTokenTypeToItsPlainForm) {
  Selection selection;
  selection.palette = Palette::kRec2020;
  selection.token_overrides["radius.medium"] = R"({"value":0.5,"unit":"rem"})";
  selection.token_overrides["motion.duration.short"] =
      R"({"value":0.25,"unit":"s"})";
  selection.token_overrides["typography.font_family.ui"] =
      R"(["Inter","system-ui"])";
  const Json document = Tokens(selection);
  const Json* tokens = document.Find("tokens");
  EXPECT_EQ(NumberOf(tokens->Find("radius.medium")->Find("value")), 8);
  EXPECT_EQ(StringOf(tokens->Find("radius.medium")->Find("type")), "dimension");
  EXPECT_EQ(NumberOf(tokens->Find("motion.duration.short")->Find("value")),
            250);
  EXPECT_EQ(StringOf(tokens->Find("motion.duration.short")->Find("type")),
            "duration");
  const Json::Array& family =
      ArrayOf(tokens->Find("typography.font_family.ui")->Find("value"));
  ASSERT_EQ(family.size(), 2U);
  EXPECT_EQ(StringOf(&family.at(0)), "Inter");
  EXPECT_EQ(StringOf(&family.at(1)), "system-ui");
  const Json::Array& bezier =
      ArrayOf(tokens->Find("motion.easing.standard")->Find("value"));
  EXPECT_EQ(bezier.size(), 4U);
  EXPECT_EQ(
      NumberOf(tokens->Find("typography.font_weight.bold")->Find("value")),
      400);
  EXPECT_EQ(StringOf(tokens->Find("opacity.disabled")->Find("type")), "number");
}

TEST_F(ProjectionTest, ShadowLayersCarryTheirMappedColoursAndPixelDimensions) {
  Selection selection;
  selection.palette = Palette::kDisplayP3;
  const Json document = Tokens(selection);
  const Json* shadow = document.Find("tokens")->Find("elevation.panel");
  EXPECT_EQ(StringOf(shadow->Find("type")), "shadow");
  const Json::Array& layers = ArrayOf(shadow->Find("value"));
  ASSERT_EQ(layers.size(), 2U);
  EXPECT_EQ(StringOf(layers[0].Find("color")->Find("space")), "display-p3");
  EXPECT_EQ(NumberOf(layers[0].Find("color")->Find("alpha")), 0.5);
  EXPECT_EQ(NumberOf(layers[0].Find("blur")), 4);
  EXPECT_EQ(NumberOf(layers[0].Find("offsetY")), 2);
  EXPECT_EQ(std::get<bool>(layers[0].Find("inset")->value), true);
  EXPECT_EQ(NumberOf(layers[1].Find("color")->Find("red")), 1);
  EXPECT_EQ(std::get<bool>(layers[1].Find("inset")->value), false);
}

TEST_F(ProjectionTest, ThePaletteSectionNamesTheThemeContextsAndOptions) {
  Selection selection;
  selection.contexts.scheme = "light";
  selection.contexts.high_contrast = true;
  selection.contexts.density = "tv";
  selection.contexts.reduced_motion = true;
  selection.palette = Palette::kRec2020;
  const Json palette =
      Parsed(ProjectSection(*Resolve(selection), ThemeSection::kPalette));
  EXPECT_EQ(StringOf(palette.Find("palette")), "rec2020");
  EXPECT_EQ(StringOf(palette.Find("theme")), "cat.lux.theme.harbour");
  const Json* contexts = palette.Find("contexts");
  EXPECT_EQ(StringOf(contexts->Find("scheme")), "light");
  EXPECT_EQ(StringOf(contexts->Find("contrast")), "high");
  EXPECT_EQ(StringOf(contexts->Find("density")), "tv");
  EXPECT_EQ(StringOf(contexts->Find("motion")), "reduced");
  EXPECT_EQ(StringOf(contexts->Find("dynamic_range")), "sdr");
  EXPECT_NE(palette.Find("options"), nullptr);
}

TEST_F(ProjectionTest, TheIconSectionHoldsEveryReplaceableIconAsPaths) {
  const std::shared_ptr<const ResolvedTheme> theme = Resolve(Selection{});
  ASSERT_NE(theme->icons, nullptr);
  EXPECT_EQ(theme->icons->size(), contract_.replaceable_icons.size());
  const Json document = Parsed(ProjectSection(*theme, ThemeSection::kIcons));
  const Json* icons = document.Find("icons");
  ASSERT_NE(icons, nullptr);
  for (const std::string& name : contract_.replaceable_icons) {
    const Json* icon = icons->Find(name);
    ASSERT_NE(icon, nullptr) << name;
    EXPECT_EQ(ArrayOf(icon->Find("view_box")).size(), 4U) << name;
    EXPECT_FALSE(ArrayOf(icon->Find("nodes")).empty()) << name;
  }
}

TEST_F(ProjectionTest, IconCommandsUseAbsoluteMoveLineCubicAndClose) {
  ThemeFiles files = Files();
  ASSERT_TRUE(files.contains("icons/play.svg")) << "fixture icon";
  files["icons/play.svg"] =
      R"(<svg viewBox="0 0 24 24"><path id="shape" fill="currentColor" )"
      R"(d="M2 2L10 2C12 2 14 4 14 6Z"/><circle cx="12" cy="12" r="3"/></svg>)";
  std::vector<Diagnostic> diagnostics;
  std::unique_ptr<ThemeResolver> resolver =
      ThemeResolver::Create(std::move(files), contract_, diagnostics);
  ASSERT_NE(resolver, nullptr) << Describe(diagnostics);
  const std::shared_ptr<const ResolvedTheme> theme =
      resolver->Resolve(Selection{}, diagnostics);
  ASSERT_NE(theme, nullptr);
  const Json document = Parsed(ProjectSection(*theme, ThemeSection::kIcons));
  const Json* play = document.Find("icons")->Find("play");
  const Json::Array& nodes = ArrayOf(play->Find("nodes"));
  const Json* path = nullptr;
  const Json* circle = nullptr;
  for (const Json& node : nodes) {
    const std::string element = StringOf(node.Find("element"));
    if (element == "path") {
      path = &node;
    } else if (element == "circle") {
      circle = &node;
    }
  }
  ASSERT_NE(path, nullptr);
  ASSERT_NE(circle, nullptr);
  const Json::Array& commands = ArrayOf(path->Find("commands"));
  ASSERT_EQ(commands.size(), 4U);
  EXPECT_EQ(ArrayOf(&commands.at(0)).size(), 3U);
  EXPECT_EQ(StringOf(&ArrayOf(&commands.at(0)).at(0)), "M");
  EXPECT_EQ(StringOf(&ArrayOf(&commands.at(1)).at(0)), "L");
  EXPECT_EQ(NumberOf(&ArrayOf(&commands.at(1)).at(1)), 10);
  EXPECT_EQ(StringOf(&ArrayOf(&commands.at(2)).at(0)), "C");
  EXPECT_EQ(ArrayOf(&commands.at(2)).size(), 7U);
  EXPECT_EQ(ArrayOf(&commands.at(3)).size(), 1U);
  EXPECT_EQ(StringOf(&ArrayOf(&commands.at(3)).at(0)), "Z");
  EXPECT_EQ(path->Find("attributes")->Find("d"), nullptr);
  EXPECT_EQ(StringOf(path->Find("attributes")->Find("fill")), "currentColor");
  EXPECT_EQ(StringOf(path->Find("attributes")->Find("id")), "shape");
  EXPECT_EQ(circle->Find("attributes")->Find("cx"), nullptr);
  EXPECT_EQ(circle->Find("attributes")->Find("r"), nullptr);
  EXPECT_FALSE(ArrayOf(circle->Find("commands")).empty());
  EXPECT_NE(path->Find("parent"), nullptr);
}

TEST_F(ProjectionTest, TheFeedPublishesAndSwitchesThePalette) {
  std::vector<Diagnostic> diagnostics;
  std::unique_ptr<ThemeFeed> feed =
      MakeThemeFeed(Create(), Selection{}, diagnostics);
  ASSERT_NE(feed, nullptr) << Describe(diagnostics);
  const SectionBodies first = feed->Bodies();
  EXPECT_FALSE(first.at(static_cast<size_t>(ThemeSection::kTokens)).empty());
  ASSERT_TRUE(feed->SelectPalette(Palette::kDisplayP3, diagnostics));
  const SectionBodies second = feed->Bodies();
  EXPECT_NE(first.at(0), second.at(0));
  EXPECT_NE(first.at(1), second.at(1));
  EXPECT_EQ(first.at(2), second.at(2));
  ASSERT_TRUE(feed->SelectPalette(Palette::kSrgb, diagnostics));
  EXPECT_EQ(feed->Bodies(), first);
}

TEST_F(ProjectionTest, TheFeedRefusesAMissingResolver) {
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(MakeThemeFeed(nullptr, Selection{}, diagnostics), nullptr);
}

TEST_F(ProjectionTest, TheFeedKeepsItsBodiesWhenASelectionFails) {
  Selection bad;
  bad.token_overrides["color.accent.played"] = R"("{color.nowhere}")";
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(MakeThemeFeed(Create(), bad, diagnostics), nullptr);
  EXPECT_FALSE(diagnostics.empty());
}

}
}
