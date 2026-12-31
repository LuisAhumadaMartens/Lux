#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <ios>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "absl/strings/str_cat.h"
#include "corpus_support.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "theme_tool.h"
#include "umbra/base/json.h"

namespace lux::theme_tool {
namespace {

namespace base = umbra::base;
namespace fs = std::filesystem;
using umbra::theme::corpus_testing::Text;
using umbra::theme::manifest_testing::Edit;
using umbra::theme::manifest_testing::Parse;
using umbra::theme::manifest_testing::ReadText;
using umbra::theme::manifest_testing::Serialise;

struct Report {
  int status = 0;
  std::vector<std::string> rules;
};

class AnimationGuideTest : public testing::Test {
 protected:
  void SetUp() override {
    folder_ =
        fs::path(testing::TempDir()) /
        absl::StrCat(
            "lux_theme_guide_",
            testing::UnitTest::GetInstance()->current_test_info()->name());
    Reset();
  }

  void TearDown() override {
    std::error_code error;
    fs::remove_all(folder_, error);
  }

  void Reset() {
    fs::remove_all(folder_);
    fs::copy(LUX_GUIDE_START_THEME, folder_, fs::copy_options::recursive);
  }

  void UseExampleIcons() {
    fs::copy(
        fs::path(LUX_THEME_GUIDE_EXAMPLES) / "icons", folder_ / "icons",
        fs::copy_options::recursive | fs::copy_options::overwrite_existing);
  }

  void Animate(const base::JsonValue& animations) {
    base::JsonValue manifest =
        Parse(ReadText((folder_ / "theme.json").string()));
    Edit(manifest, "set", "/animations", animations);
    std::ofstream stream(folder_ / "theme.json",
                         std::ios::binary | std::ios::trunc);
    stream << Serialise(manifest);
  }

  Report Check() {
    const std::string folder = folder_.string();
    const std::vector<std::string_view> arguments = {"check", "--json",
                                                     "--strict", folder};
    std::ostringstream out;
    std::ostringstream err;
    Report report;
    report.status = lux::theme_tool::Run(
        arguments, Environment{.out = &out, .err = &err, .crypto = &crypto_});
    const auto document = base::ParseJson(out.str(), {});
    if (!document.ok()) {
      ADD_FAILURE() << out.str() << err.str();
      return report;
    }
    const base::JsonValue* diagnostics = document->Find("diagnostics");
    const auto* entries =
        diagnostics == nullptr
            ? nullptr
            : std::get_if<base::JsonValue::Array>(&diagnostics->value);
    if (entries == nullptr) {
      ADD_FAILURE() << out.str();
      return report;
    }
    for (const base::JsonValue& entry : *entries) {
      std::string rule = Text(entry, "rule");
      if (rule != "theme.contrast.warning" &&
          rule != "theme.diagnostics.truncated") {
        report.rules.push_back(std::move(rule));
      }
    }
    return report;
  }

  penumbra::desktop::OpenSslCryptoProvider crypto_;
  fs::path folder_;
};

TEST_F(AnimationGuideTest, EveryExampleIsAcceptedOnTheDaylightTheme) {
  std::vector<fs::path> examples;
  for (const auto& entry : fs::directory_iterator(LUX_THEME_GUIDE_EXAMPLES)) {
    if (entry.path().extension() == ".json") {
      examples.push_back(entry.path());
    }
  }
  std::ranges::sort(examples);
  ASSERT_FALSE(examples.empty());
  for (const fs::path& example : examples) {
    Reset();
    UseExampleIcons();
    const base::JsonValue fragment = Parse(ReadText(example.string()));
    const base::JsonValue* animations = fragment.Find("animations");
    ASSERT_NE(animations, nullptr) << example;
    Animate(*animations);
    const Report report = Check();
    EXPECT_EQ(report.status, kExitOk) << example;
    EXPECT_EQ(report.rules, std::vector<std::string>()) << example;
  }
}

struct Claim {
  std::string_view name;
  std::string_view animations;
  std::string_view rule;
};

constexpr auto kClaims = std::to_array<Claim>({
    {.name = "a reversible transition starts at rest",
     .animations = R"({"playPause": {"duration_ms": 200, "tracks": [
       {"target": "icon", "property": "opacity",
        "keyframes": [{"at": 0, "value": 0}, {"at": 1, "value": 1}]}]}})",
     .rule = "theme.animation.rest"},
    {.name = "a forwards transition ends at rest",
     .animations = R"({"controls.show": {"duration_ms": 200, "tracks": [
       {"target": "region.bottom", "property": "opacity",
        "keyframes": [{"at": 0, "value": 0}, {"at": 1, "value": 0.5}]}]}})",
     .rule = "theme.animation.rest"},
    {.name = "hiding the controls may end anywhere",
     .animations = R"({"controls.hide": {"duration_ms": 200, "tracks": [
       {"target": "region.bottom", "property": "opacity",
        "keyframes": [{"at": 0, "value": 0.5}, {"at": 1, "value": 0}]}]}})",
     .rule = ""},
    {.name = "seek feedback may end anywhere",
     .animations = R"({"seek": {"duration_ms": 200, "tracks": [
       {"target": "icon", "property": "opacity",
        "keyframes": [{"at": 0, "value": 0.5}, {"at": 1, "value": 0}]}]}})",
     .rule = ""},
    {.name = "the time preview may start anywhere",
     .animations = R"({"scrub": {"duration_ms": 200, "tracks": [
       {"target": "preview", "property": "opacity",
        "keyframes": [{"at": 0, "value": 0}, {"at": 1, "value": 1}]}]}})",
     .rule = ""},
    {.name = "the knob starts at rest",
     .animations = R"({"scrub": {"duration_ms": 200, "tracks": [
       {"target": "knob", "property": "opacity",
        "keyframes": [{"at": 0, "value": 0}, {"at": 1, "value": 1}]}]}})",
     .rule = "theme.animation.rest"},
    {.name = "colour tracks are not checked for rest",
     .animations = R"({"playPause": {"duration_ms": 200, "tracks": [
       {"target": "icon", "property": "fill", "keyframes": [
         {"at": 0, "value": "{color.control.foreground}"},
         {"at": 1, "value": "{color.accent.played}"}]}]}})",
     .rule = ""},
    {.name = "a reduced variant is not checked at its start",
     .animations = R"({"playPause": {"duration_ms": 200, "tracks": [
       {"target": "icon", "property": "scale", "keyframes": [
         {"at": 0, "value": [1, 1]}, {"at": 1, "value": [1, 1]}]}],
       "reduced": {"duration_ms": 120, "tracks": [
         {"target": "icon", "property": "opacity",
          "keyframes": [{"at": 0, "value": 0}, {"at": 1, "value": 1}]}]}}})",
     .rule = ""},
    {.name = "a region has no artwork to paint",
     .animations = R"({"controls.show": {"duration_ms": 200, "tracks": [
       {"target": "region.bottom", "property": "fill", "keyframes": [
         {"at": 0, "value": "{color.control.foreground}"},
         {"at": 1, "value": "{color.accent.played}"}]}]}})",
     .rule = "theme.animation.target"},
    {.name = "the Daylight play and pause icons do not morph",
     .animations = R"({"playPause": {"duration_ms": 200, "tracks": [
       {"target": "icon", "property": "path", "keyframes": [
         {"at": 0, "value": "play"}, {"at": 1, "value": "pause"}]}]}})",
     .rule = "theme.animation.topology"},
    {.name = "more than three flashes a second are rejected",
     .animations = R"({"loading": {"duration_ms": 250, "tracks": [
       {"target": "icon", "property": "opacity", "keyframes": [
         {"at": 0, "value": 1}, {"at": 0.5, "value": 0},
         {"at": 1, "value": 1}]}]}})",
     .rule = "theme.animation.flash"},
    {.name = "a colour in a loop keeps its contrast",
     .animations = R"({"loading": {"duration_ms": 2000, "tracks": [
       {"target": "icon", "property": "fill", "keyframes": [
         {"at": 0, "value": "{color.control.foreground}"},
         {"at": 1, "value": "{color.surface.base}"}]}]}})",
     .rule = "theme.animation.contrast"},
});

TEST_F(AnimationGuideTest, CheckReportsWhatTheGuideSaysItDoes) {
  for (const Claim& claim : kClaims) {
    Reset();
    Animate(Parse(claim.animations));
    const Report report = Check();
    if (claim.rule.empty()) {
      EXPECT_EQ(report.status, kExitOk) << claim.name;
      EXPECT_EQ(report.rules, std::vector<std::string>()) << claim.name;
    } else {
      EXPECT_EQ(report.status, kExitRejected) << claim.name;
      EXPECT_NE(std::ranges::find(report.rules, claim.rule), report.rules.end())
          << claim.name;
    }
  }
}

}
}
