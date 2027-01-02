#include "umbra/text/caption_style.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "gtest/gtest.h"
#include "penumbra/interface/port_types.h"
#include "umbra/base/json.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/setting_types.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_preferences.h"

namespace umbra::text {
namespace {

using settings::Layer;

constexpr CaptionRgba kBundledText{
    .red = 0xF8, .green = 0xFA, .blue = 0xFC, .alpha = 0xFF};
constexpr CaptionRgba kBundledBackground{
    .red = 0, .green = 0, .blue = 0, .alpha = 0xB8};
constexpr double kBundledPadding = 0.667;
constexpr double kBundledRadius = 0.333;

std::string ReadFile(const std::string& path) {
  const std::ifstream stream(path, std::ios::binary);
  std::ostringstream text;
  text << stream.rdbuf();
  return text.str();
}

struct Case {
  std::string name;
  std::string rule;
  std::string member;
  std::string json;
};

std::string Text(const base::JsonValue& object, std::string_view key) {
  const base::JsonValue* value = object.Find(key);
  const auto* text =
      value == nullptr ? nullptr : std::get_if<std::string>(&value->value);
  return text == nullptr ? std::string() : *text;
}

std::vector<Case> ReadCases(std::string_view kind) {
  std::vector<Case> cases;
  const absl::StatusOr<base::JsonValue> document = base::ParseJson(
      ReadFile(std::string(LUX_CAPTION_STYLE_DIR) + "/cases.json"), {});
  EXPECT_TRUE(document.ok()) << document.status();
  if (!document.ok()) {
    return cases;
  }
  const base::JsonValue* list = document->Find(kind);
  const auto* entries = list == nullptr
                            ? nullptr
                            : std::get_if<base::JsonValue::Array>(&list->value);
  EXPECT_NE(entries, nullptr);
  if (entries == nullptr) {
    return cases;
  }
  for (const base::JsonValue& entry : *entries) {
    const base::JsonValue* style = entry.Find("style");
    EXPECT_NE(style, nullptr);
    if (style == nullptr) {
      continue;
    }
    const absl::StatusOr<std::string> json =
        base::SerializeCanonicalJson(*style);
    EXPECT_TRUE(json.ok()) << json.status();
    cases.push_back({.name = Text(entry, "name"),
                     .rule = Text(entry, "rule"),
                     .member = Text(entry, "member"),
                     .json = json.ok() ? *json : std::string()});
  }
  return cases;
}

bool Reports(const std::vector<CaptionStyleDiagnostic>& diagnostics,
             std::string_view rule, std::string_view member) {
  return std::ranges::any_of(diagnostics, [&](const auto& diagnostic) {
    return diagnostic.rule == rule && diagnostic.member == member;
  });
}

std::string Style(std::string_view id, std::string_view members) {
  std::string json = R"({"format":1,"id":")";
  json.append(id);
  json.append(R"(","name":"Test")");
  if (!members.empty()) {
    json.push_back(',');
    json.append(members);
  }
  json.push_back('}');
  return json;
}

TEST(CaptionStyleFormatTest, TheBundledStyleIsCompleteAndKeepsTodaysLook) {
  const CaptionStyleParse parsed = ParseCaptionStyle(BundledCaptionStyleJson());
  EXPECT_TRUE(parsed.diagnostics.empty());
  ASSERT_TRUE(parsed.style.has_value());
  const CaptionStyle& style = *parsed.style;
  EXPECT_EQ(style.id, kBundledCaptionStyleId);
  EXPECT_EQ(style.name, "Default");
  EXPECT_EQ(style.text, kBundledText);
  ASSERT_TRUE(style.edge.has_value());
  ASSERT_TRUE(style.edge->outline.has_value());
  EXPECT_EQ(style.edge->outline->width, 0.0);
  EXPECT_TRUE(style.edge->shadows.empty());
  ASSERT_TRUE(style.background.has_value());
  EXPECT_EQ(style.background->colour, kBundledBackground);
  EXPECT_EQ(style.background->padding, kBundledPadding);
  EXPECT_EQ(style.background->radius, kBundledRadius);
  EXPECT_EQ(BundledCaptionStyleJson(),
            ReadFile(std::string(LUX_CAPTION_STYLE_DIR) + "/default.json"));
}

TEST(CaptionStyleFormatTest, EveryValidCaseParsesWithoutADiagnostic) {
  const std::vector<Case> cases = ReadCases("valid");
  ASSERT_FALSE(cases.empty());
  for (const Case& entry : cases) {
    const CaptionStyleParse parsed = ParseCaptionStyle(entry.json);
    EXPECT_TRUE(parsed.style.has_value()) << entry.name;
    EXPECT_TRUE(parsed.diagnostics.empty()) << entry.name;
  }
}

TEST(CaptionStyleFormatTest, EveryInvalidCaseIsRefusedWithItsRuleAndMember) {
  const std::vector<Case> cases = ReadCases("invalid");
  ASSERT_FALSE(cases.empty());
  for (const Case& entry : cases) {
    const CaptionStyleParse parsed = ParseCaptionStyle(entry.json);
    EXPECT_FALSE(parsed.style.has_value()) << entry.name;
    EXPECT_TRUE(Reports(parsed.diagnostics, entry.rule, entry.member))
        << entry.name << " reported "
        << (parsed.diagnostics.empty() ? std::string("nothing")
                                       : parsed.diagnostics.front().rule + " " +
                                             parsed.diagnostics.front().member);
    for (const CaptionStyleDiagnostic& diagnostic : parsed.diagnostics) {
      EXPECT_EQ(diagnostic.severity, CaptionStyleSeverity::kError);
      EXPECT_FALSE(diagnostic.message.empty());
    }
  }
}

TEST(CaptionStyleFormatTest, EveryGroupIsRead) {
  const CaptionStyleParse parsed = ParseCaptionStyle(
      Style("com.example.captions.full",
            R"("text":{"colour":"#FFff00"},)"
            R"("outline":{"colour":"#01020380","width":0.06},)"
            R"("shadow":{"colour":"#040506","x":-0.1,"y":0.2},)"
            R"("background":{"colour":"#07080900","padding":0.5})"));
  ASSERT_TRUE(parsed.style.has_value());
  const CaptionStyle& style = *parsed.style;
  EXPECT_EQ(style.id, "com.example.captions.full");
  EXPECT_EQ(style.name, "Test");
  EXPECT_EQ(style.text,
            (CaptionRgba{.red = 255, .green = 255, .blue = 0, .alpha = 255}));
  ASSERT_TRUE(style.edge.has_value());
  EXPECT_EQ(style.edge->outline,
            (CaptionOutline{
                .colour = {.red = 1, .green = 2, .blue = 3, .alpha = 0x80},
                .width = 0.06}));
  EXPECT_EQ(style.edge->shadows,
            (std::vector<CaptionShadow>{CaptionShadow{
                .colour = {.red = 4, .green = 5, .blue = 6, .alpha = 255},
                .x = -0.1,
                .y = 0.2,
                .blur = 0.0}}));
  ASSERT_TRUE(style.background.has_value());
  EXPECT_EQ(style.background->colour,
            (CaptionRgba{.red = 7, .green = 8, .blue = 9, .alpha = 0}));
  EXPECT_EQ(style.background->padding, 0.5);
  EXPECT_FALSE(style.background->radius.has_value());
}

TEST(CaptionStyleFormatTest, AStyleWithoutGroupsSaysNothingAboutTheLook) {
  const CaptionStyleParse parsed =
      ParseCaptionStyle(Style("com.example.captions.bare", ""));
  ASSERT_TRUE(parsed.style.has_value());
  EXPECT_FALSE(parsed.style->text.has_value());
  EXPECT_FALSE(parsed.style->edge.has_value());
  EXPECT_FALSE(parsed.style->background.has_value());
}

TEST(CaptionStyleFormatTest, TextThatIsNotAJsonObjectIsRefused) {
  for (const std::string_view json :
       {std::string_view(""), std::string_view("{"), std::string_view("[]"),
        std::string_view("1"), std::string_view("\"style\""),
        std::string_view(R"({"format":1,"format":1})"),
        std::string_view("{\"name\":\"\xff\"}")}) {
    const CaptionStyleParse parsed = ParseCaptionStyle(json);
    EXPECT_FALSE(parsed.style.has_value()) << json;
    ASSERT_EQ(parsed.diagnostics.size(), 1U) << json;
    EXPECT_EQ(parsed.diagnostics.front().rule, "caption_style.json") << json;
    EXPECT_FALSE(parsed.diagnostics.front().message.empty());
  }
}

TEST(CaptionStyleFormatTest, ADocumentOverTheSizeLimitIsNotParsed) {
  std::string json = Style("com.example.captions.large", "");
  json.append(kCaptionStyleMaxBytes, ' ');
  const CaptionStyleParse parsed = ParseCaptionStyle(json);
  EXPECT_FALSE(parsed.style.has_value());
  ASSERT_EQ(parsed.diagnostics.size(), 1U);
  EXPECT_EQ(parsed.diagnostics.front().rule, "caption_style.size");

  std::string largest = Style("com.example.captions.large", "");
  largest.append(kCaptionStyleMaxBytes - largest.size(), ' ');
  EXPECT_TRUE(ParseCaptionStyle(largest).style.has_value());
}

TEST(CaptionStyleFormatTest, DeepOrWideDocumentsAreRefused) {
  EXPECT_FALSE(ParseCaptionStyle(Style("com.example.captions.deep",
                                       R"("text":{"colour":{"a":{"b":{}}}})"))
                   .style.has_value());
  std::string members;
  for (int index = 0; index < 20; ++index) {
    members.append(index == 0 ? "" : ",");
    members.append("\"m" + std::to_string(index) + "\":0");
  }
  const CaptionStyleParse wide =
      ParseCaptionStyle(Style("com.example.captions.wide", members));
  EXPECT_FALSE(wide.style.has_value());
  ASSERT_EQ(wide.diagnostics.size(), 1U);
  EXPECT_EQ(wide.diagnostics.front().rule, "caption_style.json");
}

TEST(CaptionStyleFormatTest, TheSchemaMemberMustBeText) {
  const CaptionStyleParse parsed =
      ParseCaptionStyle(Style("com.example.captions.schema", R"("$schema":1)"));
  EXPECT_FALSE(parsed.style.has_value());
  EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.value", "/$schema"));
}

TEST(CaptionStyleFormatTest, TheFormatIsTheNumberOneHoweverItIsWritten) {
  for (const std::string_view format : {"1", "1.0", "1e0", "10e-1"}) {
    const CaptionStyleParse parsed =
        ParseCaptionStyle(R"({"format":)" + std::string(format) +
                          R"(,"id":"com.example.captions.one","name":"One"})");
    EXPECT_TRUE(parsed.style.has_value()) << format;
  }
  for (const std::string_view format :
       {"1.5", "0", "-1", "2", R"("1")", "true", "null", "[1]"}) {
    const CaptionStyleParse parsed =
        ParseCaptionStyle(R"({"format":)" + std::string(format) +
                          R"(,"id":"com.example.captions.one","name":"One"})");
    EXPECT_FALSE(parsed.style.has_value()) << format;
    EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.format", "/format"))
        << format;
  }
}

TEST(CaptionStyleFormatTest, AReportedMemberIsAJsonPointer) {
  const CaptionStyleParse parsed = ParseCaptionStyle(
      Style("com.example.captions.keys",
            R"("a/b":0,"c~d":0,"":0,"text":{"colour":"#000000","e/~f":0})"));
  EXPECT_FALSE(parsed.style.has_value());
  EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.member", "/a~1b"));
  EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.member", "/c~0d"));
  EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.member", "/"));
  EXPECT_TRUE(
      Reports(parsed.diagnostics, "caption_style.member", "/text/e~1~0f"));
  EXPECT_EQ(parsed.diagnostics.size(), 4U);
}

TEST(CaptionStyleFormatTest, TheNameLimitCountsCharactersNotBytes) {
  std::string name;
  for (int index = 0; index < 64; ++index) {
    name.append("\xC3\xA9");
  }
  const std::string head = R"({"format":1,"id":"com.example.captions.n",)";
  EXPECT_TRUE(
      ParseCaptionStyle(head + R"("name":")" + name + "\"}").style.has_value());
  EXPECT_FALSE(ParseCaptionStyle(head + R"("name":")" + name + "\xC3\xA9\"}")
                   .style.has_value());
}

TEST(CaptionStyleFormatTest, EveryProblemOfADocumentIsReportedUpToTheLimit) {
  const CaptionStyleParse parsed = ParseCaptionStyle(
      R"({"format":3,"id":"Bad","name":"","text":{"colour":"red"},)"
      R"("outline":{"colour":"#000000","width":1},"extra":true})");
  EXPECT_FALSE(parsed.style.has_value());
  EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.format", "/format"));
  EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.id", "/id"));
  EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.name", "/name"));
  EXPECT_TRUE(
      Reports(parsed.diagnostics, "caption_style.colour", "/text/colour"));
  EXPECT_TRUE(
      Reports(parsed.diagnostics, "caption_style.value", "/outline/width"));
  EXPECT_TRUE(Reports(parsed.diagnostics, "caption_style.member", "/extra"));
  EXPECT_EQ(parsed.diagnostics.size(), 6U);

  std::string members;
  for (int index = 0; index < 14; ++index) {
    members.append("\"m" + std::to_string(index) + "\":0,");
  }
  const CaptionStyleParse many = ParseCaptionStyle(
      "{" + members + R"("format":1,"id":"com.example.captions.m"})");
  EXPECT_FALSE(many.style.has_value());
  EXPECT_EQ(many.diagnostics.size(), 15U);
}

TEST(CaptionStyleFormatTest, TheDiagnosticsOfOneDocumentAreCapped) {
  std::string groups;
  for (const std::string_view group : {"text", "outline", "shadow"}) {
    groups.append("\"" + std::string(group) + "\":{");
    for (int index = 0; index < 15; ++index) {
      groups.append("\"m" + std::to_string(index) + "\":0,");
    }
    groups.append(R"("colour":"#000000"},)");
  }
  const CaptionStyleParse parsed = ParseCaptionStyle(
      "{" + groups + R"("format":1,"id":"com.example.captions.m","name":"M"})");
  EXPECT_FALSE(parsed.style.has_value());
  EXPECT_EQ(parsed.diagnostics.size(), kCaptionStyleMaxDiagnostics);
}

TEST(CaptionStyleFormatTest, LowContrastOnAMostlyOpaqueBoxIsAWarning) {
  const CaptionStyleParse low = ParseCaptionStyle(Style(
      "com.example.captions.low",
      R"("text":{"colour":"#777777"},"background":{"colour":"#888888"})"));
  ASSERT_TRUE(low.style.has_value());
  ASSERT_EQ(low.diagnostics.size(), 1U);
  EXPECT_EQ(low.diagnostics.front().severity, CaptionStyleSeverity::kWarning);
  EXPECT_EQ(low.diagnostics.front().rule, "caption_style.contrast");
  EXPECT_EQ(low.diagnostics.front().member, "/text/colour");

  EXPECT_TRUE(ParseCaptionStyle(Style("com.example.captions.clear",
                                      R"("text":{"colour":"#777777"},)"
                                      R"("background":{"colour":"#8888887f"})"))
                  .diagnostics.empty());
  EXPECT_TRUE(ParseCaptionStyle(Style("com.example.captions.high",
                                      R"("text":{"colour":"#ffffff"},)"
                                      R"("background":{"colour":"#000000"})"))
                  .diagnostics.empty());
  EXPECT_TRUE(ParseCaptionStyle(Style("com.example.captions.text",
                                      R"("text":{"colour":"#777777"})"))
                  .diagnostics.empty());
}

TEST(CaptionStyleStoreTest, HoldsTheBundledStyleFromTheStart) {
  const CaptionStyleStore store;
  EXPECT_EQ(store.Bundled().id, kBundledCaptionStyleId);
  const std::vector<const CaptionStyle*> styles = store.List();
  ASSERT_EQ(styles.size(), 2U);
  EXPECT_EQ(styles.front(), &store.Bundled());
  EXPECT_EQ(styles.back()->id, kSoftCaptionStyleId);
  const CaptionStyleSelection bundled = store.Select(kBundledCaptionStyleId);
  EXPECT_EQ(bundled.style, &store.Bundled());
  EXPECT_FALSE(bundled.unknown);
}

TEST(CaptionStyleStoreTest, AnEmptyIdentifierAttachesNothingAndIsNotUnknown) {
  const CaptionStyleStore store;
  const CaptionStyleSelection none = store.Select("");
  EXPECT_EQ(none.style, nullptr);
  EXPECT_FALSE(none.unknown);
  const CaptionStyleSelection missing =
      store.Select("com.example.captions.absent");
  EXPECT_EQ(missing.style, nullptr);
  EXPECT_TRUE(missing.unknown);
}

TEST(CaptionStyleStoreTest, RegistersAStyleAndReplacesItByIdentifier) {
  CaptionStyleStore store;
  const CaptionStyleReport first = store.Register(
      Style("com.example.captions.one", R"("text":{"colour":"#ff0000"})"));
  EXPECT_TRUE(first.registered);
  EXPECT_EQ(first.id, "com.example.captions.one");
  EXPECT_TRUE(first.diagnostics.empty());
  const CaptionStyleSelection selected =
      store.Select("com.example.captions.one");
  ASSERT_NE(selected.style, nullptr);
  EXPECT_EQ(selected.style->text->red, 255);

  const CaptionStyleReport second = store.Register(
      Style("com.example.captions.one", R"("text":{"colour":"#00ff00"})"));
  EXPECT_TRUE(second.registered);
  const CaptionStyleSelection replaced =
      store.Select("com.example.captions.one");
  ASSERT_NE(replaced.style, nullptr);
  EXPECT_EQ(replaced.style->text->green, 255);
  EXPECT_EQ(store.List().size(), 3U);
}

TEST(CaptionStyleStoreTest, ARefusedDocumentChangesNothing) {
  CaptionStyleStore store;
  ASSERT_TRUE(store
                  .Register(Style("com.example.captions.one",
                                  R"("text":{"colour":"#ff0000"})"))
                  .registered);
  const CaptionStyleReport refused = store.Register(
      Style("com.example.captions.one", R"("text":{"colour":"green"})"));
  EXPECT_FALSE(refused.registered);
  EXPECT_TRUE(refused.id.empty());
  EXPECT_TRUE(
      Reports(refused.diagnostics, "caption_style.colour", "/text/colour"));
  EXPECT_EQ(store.Select("com.example.captions.one").style->text->red, 255);
}

TEST(CaptionStyleStoreTest, AWarningDoesNotRefuseARegistration) {
  CaptionStyleStore store;
  const CaptionStyleReport report = store.Register(Style(
      "com.example.captions.low",
      R"("text":{"colour":"#777777"},"background":{"colour":"#888888"})"));
  EXPECT_TRUE(report.registered);
  EXPECT_TRUE(
      Reports(report.diagnostics, "caption_style.contrast", "/text/colour"));
}

TEST(CaptionStyleStoreTest, TheBundledIdentifierCannotBeRegistered) {
  CaptionStyleStore store;
  const CaptionStyleReport report = store.Register(
      Style(kBundledCaptionStyleId, R"("text":{"colour":"#ff0000"})"));
  EXPECT_FALSE(report.registered);
  EXPECT_EQ(report.id, kBundledCaptionStyleId);
  EXPECT_TRUE(
      Reports(report.diagnostics, "caption_style.registry.bundled", "/id"));
  EXPECT_EQ(store.Bundled().text, kBundledText);
}

TEST(CaptionStyleStoreTest, TheBuiltInSoftDocumentIsRefusedButStaysSelectable) {
  CaptionStyleStore store;
  const CaptionStyleParse parsed = ParseCaptionStyle(SoftCaptionStyleJson());
  ASSERT_TRUE(parsed.style.has_value());
  EXPECT_EQ(parsed.style->id, kSoftCaptionStyleId);
  const auto initial = store.Select(kSoftCaptionStyleId);
  ASSERT_NE(initial.style, nullptr);
  EXPECT_EQ(*initial.style, *parsed.style);

  const CaptionStyleReport report = store.Register(SoftCaptionStyleJson());
  EXPECT_FALSE(report.registered);
  EXPECT_EQ(report.id, kSoftCaptionStyleId);
  ASSERT_EQ(report.diagnostics.size(), 1U);
  EXPECT_EQ(report.diagnostics.front().severity, CaptionStyleSeverity::kError);
  EXPECT_TRUE(
      Reports(report.diagnostics, "caption_style.registry.bundled", "/id"));
  const auto selected = store.Select(kSoftCaptionStyleId);
  EXPECT_FALSE(selected.unknown);
  ASSERT_EQ(selected.style, initial.style);
  EXPECT_EQ(*selected.style, *parsed.style);
}

TEST(CaptionStyleStoreTest, HoldsALimitedNumberOfRegisteredStyles) {
  CaptionStyleStore store;
  for (std::size_t index = 0; index < kCaptionStyleMaxRegistered; ++index) {
    ASSERT_TRUE(store
                    .Register(Style(
                        "com.example.captions.s" + std::to_string(index), ""))
                    .registered);
  }
  const CaptionStyleReport full =
      store.Register(Style("com.example.captions.more", ""));
  EXPECT_FALSE(full.registered);
  EXPECT_TRUE(Reports(full.diagnostics, "caption_style.registry.full", "/id"));
  EXPECT_TRUE(store.Select("com.example.captions.more").unknown);
  EXPECT_TRUE(store
                  .Register(Style("com.example.captions.s0",
                                  R"("text":{"colour":"#ff0000"})"))
                  .registered);
  EXPECT_EQ(store.List().size(), kCaptionStyleMaxRegistered + 2);
}

class CaptionAppearanceTest : public testing::Test {
 protected:
  void Attach(std::string_view id) {
    ASSERT_TRUE(store_
                    .Set(Layer::kIntegrator, settings::kTextCaptionStyleId,
                         std::string(id))
                    .ok());
  }

  CaptionAppearance Resolve(const penumbra::CaptionDefaults& device = {}) {
    return ResolveCaptionAppearance(store_.TakeSnapshot(), styles_, device);
  }

  settings::Store store_{settings::GetRegistry(), settings::Platform::kLinux};
  CaptionStyleStore styles_;
};

penumbra::CaptionDefaults DeviceDefaults() {
  return {
      .font_family = penumbra::CaptionFontFamily::kCasual,
      .font_size_scale = 1.5,
      .text_color = penumbra::CaptionColor{.red = 1, .green = 2, .blue = 3},
      .text_opacity = 0.5,
      .background_color =
          penumbra::CaptionColor{.red = 4, .green = 5, .blue = 6},
      .background_opacity = 0.25,
      .window_color = penumbra::CaptionColor{.red = 7, .green = 8, .blue = 9},
      .window_opacity = 1.0,
      .edge_style = penumbra::CaptionEdgeStyle::kUniform};
}

TEST_F(CaptionAppearanceTest,
       NothingAttachedAndNoDeviceDefaultIsTheBundledLook) {
  const CaptionAppearance appearance = Resolve();
  EXPECT_TRUE(appearance.style_id.empty());
  EXPECT_EQ(appearance.text, kBundledText);
  EXPECT_FALSE(appearance.edge_style.has_value());
  EXPECT_FALSE(appearance.outline.has_value());
  EXPECT_TRUE(appearance.shadows.empty());
  EXPECT_EQ(appearance.background, kBundledBackground);
  EXPECT_EQ(appearance.background_padding, kBundledPadding);
  EXPECT_EQ(appearance.background_radius, kBundledRadius);
  EXPECT_EQ(appearance.window, CaptionRgba{});
  EXPECT_EQ(appearance.font_family, penumbra::CaptionFontFamily::kDefault);
  EXPECT_EQ(appearance.font_size_scale, 1.0);
}

TEST_F(CaptionAppearanceTest, DeviceDefaultsFillInWhenNothingIsAttached) {
  const CaptionAppearance appearance = Resolve(DeviceDefaults());
  EXPECT_TRUE(appearance.style_id.empty());
  EXPECT_EQ(appearance.text,
            (CaptionRgba{.red = 1, .green = 2, .blue = 3, .alpha = 128}));
  EXPECT_EQ(appearance.edge_style, penumbra::CaptionEdgeStyle::kUniform);
  EXPECT_FALSE(appearance.outline.has_value());
  EXPECT_EQ(appearance.background,
            (CaptionRgba{.red = 4, .green = 5, .blue = 6, .alpha = 64}));
  EXPECT_EQ(appearance.background_padding, kBundledPadding);
  EXPECT_EQ(appearance.background_radius, kBundledRadius);
  EXPECT_EQ(appearance.window,
            (CaptionRgba{.red = 7, .green = 8, .blue = 9, .alpha = 255}));
  EXPECT_EQ(appearance.font_family, penumbra::CaptionFontFamily::kCasual);
  EXPECT_EQ(appearance.font_size_scale, 1.5);
}

TEST_F(CaptionAppearanceTest, ADeviceColourAloneKeepsTheBundledOpacity) {
  penumbra::CaptionDefaults device;
  device.background_color =
      penumbra::CaptionColor{.red = 10, .green = 20, .blue = 30};
  device.text_opacity = 0.0;
  device.window_color =
      penumbra::CaptionColor{.red = 40, .green = 50, .blue = 60};
  const CaptionAppearance appearance = Resolve(device);
  EXPECT_EQ(appearance.background,
            (CaptionRgba{.red = 10,
                         .green = 20,
                         .blue = 30,
                         .alpha = kBundledBackground.alpha}));
  EXPECT_EQ(appearance.text, (CaptionRgba{.red = kBundledText.red,
                                          .green = kBundledText.green,
                                          .blue = kBundledText.blue,
                                          .alpha = 0}));
  EXPECT_EQ(appearance.window,
            (CaptionRgba{.red = 40, .green = 50, .blue = 60, .alpha = 0}));
}

TEST_F(CaptionAppearanceTest, DeviceValuesOutOfRangeAreIgnored) {
  penumbra::CaptionDefaults device;
  device.text_opacity = 1.5;
  device.background_opacity = -0.1;
  device.font_size_scale = 0.0;
  const CaptionAppearance appearance = Resolve(device);
  EXPECT_EQ(appearance.text, kBundledText);
  EXPECT_EQ(appearance.background, kBundledBackground);
  EXPECT_EQ(appearance.font_size_scale, 1.0);
}

TEST_F(CaptionAppearanceTest,
       AnAttachedStyleBeatsTheDeviceDefaultFieldByField) {
  ASSERT_TRUE(styles_
                  .Register(Style("com.example.captions.text",
                                  R"("text":{"colour":"#ffff00"})"))
                  .registered);
  Attach("com.example.captions.text");
  const CaptionAppearance appearance = Resolve(DeviceDefaults());
  EXPECT_EQ(appearance.style_id, "com.example.captions.text");
  EXPECT_EQ(appearance.text,
            (CaptionRgba{.red = 255, .green = 255, .blue = 0, .alpha = 255}));
  EXPECT_EQ(appearance.edge_style, penumbra::CaptionEdgeStyle::kUniform);
  EXPECT_EQ(appearance.background,
            (CaptionRgba{.red = 4, .green = 5, .blue = 6, .alpha = 64}));
  EXPECT_EQ(appearance.font_family, penumbra::CaptionFontFamily::kCasual);
}

TEST_F(CaptionAppearanceTest, AnAttachedEdgeReplacesTheWholeDeviceEdge) {
  ASSERT_TRUE(
      styles_
          .Register(Style("com.example.captions.shadow",
                          R"("shadow":{"colour":"#000000","x":0.1,"y":0.1})"))
          .registered);
  ASSERT_TRUE(
      styles_
          .Register(Style("com.example.captions.plain",
                          R"("outline":{"colour":"#000000","width":0},)"
                          R"("shadow":{"colour":"#000000","x":0,"y":0})"))
          .registered);
  Attach("com.example.captions.shadow");
  const CaptionAppearance shadow = Resolve(DeviceDefaults());
  EXPECT_FALSE(shadow.edge_style.has_value());
  EXPECT_FALSE(shadow.outline.has_value());
  EXPECT_EQ(shadow.shadows,
            (std::vector<CaptionShadow>{CaptionShadow{
                .colour = {.red = 0, .green = 0, .blue = 0, .alpha = 255},
                .x = 0.1,
                .y = 0.1,
                .blur = 0.0}}));
  Attach("com.example.captions.plain");
  const CaptionAppearance plain = Resolve(DeviceDefaults());
  EXPECT_FALSE(plain.edge_style.has_value());
  EXPECT_FALSE(plain.outline.has_value());
  EXPECT_TRUE(plain.shadows.empty());
}

TEST_F(CaptionAppearanceTest, AnAttachedBackgroundKeepsTheBundledBoxItOmits) {
  ASSERT_TRUE(styles_
                  .Register(Style("com.example.captions.box",
                                  R"("background":{"colour":"#11223344",)"
                                  R"("radius":0})"))
                  .registered);
  Attach("com.example.captions.box");
  const CaptionAppearance appearance = Resolve(DeviceDefaults());
  EXPECT_EQ(
      appearance.background,
      (CaptionRgba{.red = 0x11, .green = 0x22, .blue = 0x33, .alpha = 0x44}));
  EXPECT_EQ(appearance.background_padding, kBundledPadding);
  EXPECT_EQ(appearance.background_radius, 0.0);
}

TEST_F(CaptionAppearanceTest, AttachingTheBundledStyleHidesTheDeviceLook) {
  Attach(kBundledCaptionStyleId);
  const CaptionAppearance appearance = Resolve(DeviceDefaults());
  EXPECT_EQ(appearance.style_id, kBundledCaptionStyleId);
  EXPECT_EQ(appearance.text, kBundledText);
  EXPECT_FALSE(appearance.edge_style.has_value());
  EXPECT_EQ(appearance.background, kBundledBackground);
  EXPECT_EQ(appearance.window,
            (CaptionRgba{.red = 7, .green = 8, .blue = 9, .alpha = 255}));
}

TEST_F(CaptionAppearanceTest,
       AnUnknownIdentifierAttachesNothingUntilRegistered) {
  Attach("com.example.captions.later");
  EXPECT_TRUE(Resolve().style_id.empty());
  EXPECT_EQ(Resolve().text, kBundledText);
  ASSERT_TRUE(styles_
                  .Register(Style("com.example.captions.later",
                                  R"("text":{"colour":"#ffff00"})"))
                  .registered);
  EXPECT_EQ(Resolve().style_id, "com.example.captions.later");
  EXPECT_EQ(Resolve().text.blue, 0);
}

TEST_F(CaptionAppearanceTest, TheSettingsStyleSourceIgnoresTheDeviceDefaults) {
  ASSERT_TRUE(store_
                  .Set(Layer::kUser, settings::kTextStyleSource,
                       settings::TextStyleSource::kSettings)
                  .ok());
  const CaptionAppearance appearance = Resolve(DeviceDefaults());
  EXPECT_EQ(appearance.text, kBundledText);
  EXPECT_FALSE(appearance.edge_style.has_value());
  EXPECT_EQ(appearance.background, kBundledBackground);
  EXPECT_EQ(appearance.window, CaptionRgba{});
  EXPECT_EQ(appearance.font_family, penumbra::CaptionFontFamily::kDefault);
  EXPECT_EQ(appearance.font_size_scale, 1.0);
}

struct Drawn {
  std::uint8_t red = 0;
  std::string source;
};

Drawn DrawnTextRed(const penumbra::CaptionPreferences& required,
                   const std::optional<std::uint8_t>& author,
                   const CaptionAppearance& base) {
  if (required.text_color.has_value()) {
    return {.red = required.text_color->red, .source = "required"};
  }
  if (author.has_value()) {
    return {.red = *author, .source = "author"};
  }
  return {.red = base.text.red, .source = "base"};
}

TEST_F(CaptionAppearanceTest,
       RequiredThenAuthorThenAttachedThenDeviceDefaultThenBundled) {
  constexpr std::uint8_t kRequired = 10;
  constexpr std::uint8_t kAuthor = 20;
  constexpr std::uint8_t kAttached = 0x30;
  constexpr std::uint8_t kDevice = 40;
  ASSERT_TRUE(styles_
                  .Register(Style("com.example.captions.order",
                                  R"("text":{"colour":"#300000"})"))
                  .registered);
  penumbra::CaptionPreferences platform;
  platform.text_color =
      penumbra::CaptionColor{.red = kRequired, .green = 0, .blue = 0};
  platform.defaults.text_color =
      penumbra::CaptionColor{.red = kDevice, .green = 0, .blue = 0};
  std::optional<std::uint8_t> author = kAuthor;
  Attach("com.example.captions.order");
  const auto drawn = [&] {
    const settings::Snapshot snapshot = store_.TakeSnapshot();
    return DrawnTextRed(
        ResolveCaptionPreferences(snapshot, platform), author,
        ResolveCaptionAppearance(snapshot, styles_, platform.defaults));
  };

  EXPECT_EQ(drawn().red, kRequired);
  EXPECT_EQ(drawn().source, "required");

  platform.text_color.reset();
  EXPECT_EQ(drawn().red, kAuthor);
  EXPECT_EQ(drawn().source, "author");

  author.reset();
  EXPECT_EQ(drawn().red, kAttached);
  EXPECT_EQ(drawn().source, "base");

  Attach("");
  EXPECT_EQ(drawn().red, kDevice);

  platform.defaults.text_color.reset();
  EXPECT_EQ(drawn().red, kBundledText.red);

  ASSERT_TRUE(
      store_
          .Set(Layer::kUser, settings::kTextTextColour, std::string("#0b0000"))
          .ok());
  author = kAuthor;
  Attach("com.example.captions.order");
  EXPECT_EQ(drawn().red, 0x0B);
  EXPECT_EQ(drawn().source, "required");
}

}
}
