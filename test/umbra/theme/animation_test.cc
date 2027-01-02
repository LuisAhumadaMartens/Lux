#include "umbra/theme/animation.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "gtest/gtest.h"
#include "manifest_test_support.h"
#include "theme_test_support.h"
#include "umbra/base/json.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/manifest.h"
#include "umbra/theme/projection.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

using manifest_testing::Edit;
using manifest_testing::FilesFor;
using manifest_testing::Parse;
using manifest_testing::ReadText;
using manifest_testing::Serialise;
using testing_support::Describe;
using testing_support::HasRule;

std::string Quote(const std::string& text) { return "\"" + text + "\""; }

std::map<std::string, std::string> PassingColours() {
  return {{"color.surface.base", Quote("#101010")},
          {"color.surface.elevated", Quote("#1c1c1c")},
          {"color.text.primary", Quote("#ffffff")},
          {"color.text.secondary", Quote("#d0d0d0")},
          {"color.control.background", Quote("#202020")},
          {"color.control.foreground", Quote("#ffffff")},
          {"color.control.hover", Quote("#303030")},
          {"color.control.pressed", Quote("#101010")},
          {"color.control.disabled", Quote("#404040")},
          {"color.text.disabled", Quote("#808080")},
          {"color.focus.ring", Quote("#80c0ff")}};
}

std::string Svg(size_t segments, bool closed = true) {
  std::string path = "M 1 1";
  for (size_t index = 0; index < segments; ++index) {
    path += index % 2 == 0 ? " L 20 2" : " L 2 20";
  }
  if (closed) {
    path += " Z";
  }
  return absl::StrCat(R"(<svg viewBox="0 0 24 24"><path id="glyph" d=")", path,
                      R"("/></svg>)");
}

const std::string kFlashTrack =
    R"({"target":"icon","property":"opacity","keyframes":[)"
    R"({"at":0,"value":1},{"at":0.5,"value":0},{"at":1,"value":1}]})";

class AnimationTest : public testing::Test {
 protected:
  void SetUp() override {
    contract_ = EmbeddedContract();
    manifest_ =
        Parse(ReadText(absl::StrCat(LUX_THEME_FIXTURES, "/slate.theme.json")));
    colours_ = PassingColours();
    colours_["color.accent.played"] = Quote("#ffffff");
  }

  void Set(const std::string& pointer, const std::string& json) {
    Edit(manifest_, "set", pointer, Parse(json));
  }

  [[nodiscard]] ThemeFiles Files() const {
    ThemeFiles files = FilesFor(Serialise(manifest_), contract_, colours_);
    for (const auto& [path, svg] : svgs_) {
      files[path] = svg;
    }
    return files;
  }

  [[nodiscard]] std::vector<Diagnostic> Validate() const {
    std::vector<Diagnostic> diagnostics;
    ValidateTheme(Files(), contract_, diagnostics);
    return diagnostics;
  }

  std::unique_ptr<ThemeResolver> Create(std::vector<Diagnostic>& diagnostics) {
    return ThemeResolver::Create(Files(), contract_, diagnostics);
  }

  std::shared_ptr<const ResolvedTheme> Resolve(
      bool reduced_motion = false, Palette palette = Palette::kSrgb) {
    std::vector<Diagnostic> diagnostics;
    const std::unique_ptr<ThemeResolver> resolver = Create(diagnostics);
    EXPECT_NE(resolver, nullptr) << Describe(diagnostics);
    if (resolver == nullptr) {
      return nullptr;
    }
    Selection selection;
    selection.contexts.reduced_motion = reduced_motion;
    selection.palette = palette;
    std::shared_ptr<const ResolvedTheme> theme =
        resolver->Resolve(selection, diagnostics);
    EXPECT_NE(theme, nullptr) << Describe(diagnostics);
    return theme;
  }

  std::string Rejected(const std::string& rule) {
    const std::vector<Diagnostic> diagnostics = Validate();
    EXPECT_TRUE(HasRule(diagnostics, rule)) << Describe(diagnostics);
    return Describe(diagnostics);
  }

  Contract contract_;
  base::JsonValue manifest_;
  std::map<std::string, std::string> colours_;
  std::map<std::string, std::string> svgs_;
};

TEST_F(AnimationTest, SettingsMenuStyleDefaultsAndAcceptsEveryStyle) {
  const auto default_theme = Resolve();
  ASSERT_NE(default_theme, nullptr);
  EXPECT_TRUE(default_theme->card_styles.settings_menu.empty());
  Set("/requires/contract", "2");
  const auto unnamed = Resolve();
  ASSERT_NE(unnamed, nullptr);
  EXPECT_EQ(unnamed->card_styles.settings_menu, "panel");
  Set("/requires/contract", "1");
  Set("/settingsMenu", R"("panel")");
  EXPECT_NE(Rejected("theme.contract.requires").find("/settingsMenu"),
            std::string::npos);
  Set("/requires/contract", "2");
  for (const std::string_view style : {"panel", "list", "sheet", "drawer"}) {
    Set("/settingsMenu", Quote(std::string(style)));
    const auto theme = Resolve();
    ASSERT_NE(theme, nullptr);
    EXPECT_EQ(theme->card_styles.settings_menu, style);
  }
  for (const std::string_view style : {R"("grid")", "true", "null"}) {
    Set("/settingsMenu", std::string(style));
    EXPECT_NE(Rejected("theme.menu.style").find("/settingsMenu"),
              std::string::npos);
  }
}

TEST_F(AnimationTest, StatisticsLookIsUnsetUntilAThemeNamesIt) {
  Set("/requires/contract", "2");
  const auto unnamed = Resolve();
  ASSERT_NE(unnamed, nullptr);
  EXPECT_EQ(unnamed->statistics, ThemeStatistics{});
  for (const std::string_view surface : {"bare", "box", "glass", "corner"}) {
    Set("/statistics",
        absl::StrCat(R"({"surface":")", surface, R"(","inSettings":true})"));
    const auto theme = Resolve();
    ASSERT_NE(theme, nullptr);
    EXPECT_EQ(theme->statistics,
              (ThemeStatistics{.surface = std::string(surface),
                               .in_settings = true}));
  }
}

TEST_F(AnimationTest, StatisticsLookNeedsKnownMembersAndContractTwo) {
  Set("/statistics", R"({"surface":"box"})");
  EXPECT_NE(Rejected("theme.contract.requires").find("/statistics"),
            std::string::npos);
  Set("/requires/contract", "2");
  const std::array<std::pair<std::string_view, std::string_view>, 4> cases = {{
      {R"("box")", "/statistics"},
      {R"({"surface":"round"})", "/statistics/surface"},
      {R"({"inSettings":1})", "/statistics/inSettings"},
      {R"({"trigger":"tap"})", "/statistics/trigger"},
  }};
  for (const auto& [value, path] : cases) {
    Set("/statistics", std::string(value));
    EXPECT_NE(Rejected("theme.statistics").find(path), std::string::npos)
        << value;
  }
}

TEST_F(AnimationTest, TechnicalDetailsAreOffUntilAThemeAsksForThem) {
  Set("/requires/contract", "2");
  const auto unnamed = Resolve();
  ASSERT_NE(unnamed, nullptr);
  EXPECT_FALSE(unnamed->detailed);
  Set("/detailed", "true");
  const auto detailed = Resolve();
  ASSERT_NE(detailed, nullptr);
  EXPECT_TRUE(detailed->detailed);
}

TEST_F(AnimationTest, TechnicalDetailsAreAFlagThatNeedsContractTwo) {
  Set("/detailed", "true");
  EXPECT_NE(Rejected("theme.contract.requires").find("/detailed"),
            std::string::npos);
  Set("/requires/contract", "2");
  for (const std::string_view value : {R"("yes")", "1", "null"}) {
    Set("/detailed", std::string(value));
    EXPECT_NE(Rejected("theme.detailed").find("/detailed"), std::string::npos)
        << value;
  }
}

TEST_F(AnimationTest, MenuSlotsResolveOnlyWithFullMotion) {
  constexpr std::array<std::string_view, 4> kSlots = {
      "menu.open", "menu.page", "menu.choice", "menu.close"};
  for (const std::string_view slot : kSlots) {
    const bool closing = slot == "menu.close";
    const std::string path = absl::StrCat("/animations/", slot);
    const std::string track = absl::StrCat(
        R"({"target":")", slot == "menu.choice" ? "menu.selection" : "menu",
        R"(","property":"opacity","keyframes":[{"at":0,"value":)",
        closing ? 1 : 0, R"(},{"at":1,"value":)", closing ? 0 : 1, "}]}");
    Set(path, absl::StrCat(R"({"duration_ms":110,"tracks":[)", track, "]}"));
    EXPECT_NE(Rejected("theme.contract.requires").find(path),
              std::string::npos);
  }
  Set("/requires/contract", "2");
  const auto full = Resolve();
  const auto reduced = Resolve(true);
  ASSERT_NE(full, nullptr);
  ASSERT_NE(reduced, nullptr);
  for (const std::string_view slot : kSlots) {
    const std::string name(slot);
    EXPECT_TRUE(full->animations.contains(name)) << slot;
    EXPECT_FALSE(reduced->animations.contains(name)) << slot;
    EXPECT_EQ(std::ranges::find(full->reduced_animation_slots, slot),
              full->reduced_animation_slots.end());
  }

  for (const std::string_view slot : kSlots) {
    const std::string path = absl::StrCat("/animations/", slot);
    Set(path + "/reduced", R"({"duration_ms":110,"tracks":[]})");
    EXPECT_NE(Rejected("theme.animation.reduced").find(path + "/reduced"),
              std::string::npos);
    Edit(manifest_, "remove", path + "/reduced", {});
    Set(path + "/tracks/0/target", R"("menu.quality")");
    EXPECT_NE(
        Rejected("theme.animation.target").find(path + "/tracks/0/target"),
        std::string::npos);
    Edit(manifest_, "remove", path, {});
  }
}

TEST_F(AnimationTest, AcceptsTheExampleAnimations) {
  const std::vector<Diagnostic> diagnostics = Validate();
  EXPECT_FALSE(HasErrors(diagnostics)) << Describe(diagnostics);
}

TEST_F(AnimationTest, ResolvesAndDecodesATelevisionVariant) {
  Set("/animations/controls.show", R"({
    "duration_ms": 250,
    "tracks": [{"target":"region.bottom","property":"opacity",
                "keyframes":[{"at":0,"value":0},{"at":1,"value":1}]}],
    "reduced": {"duration_ms": 1,
      "tracks": [{"target":"region.bottom","property":"opacity",
                  "keyframes":[{"at":0,"value":0},{"at":1,"value":1}]}]},
    "tv": {"duration_ms": 360,
      "tracks": [{"target":"region.bottom","property":"translate",
                  "bottom_height":{"extra_px":45},
                  "keyframes":[{"at":0,"value":[0,1]},{"at":1,"value":[0,0]}]}]}
  })");
  Set("/requires/contract", "2");
  Rejected("theme.animation.tv");
  Set("/requires/contract", "3");
  const auto theme = Resolve();
  ASSERT_NE(theme, nullptr);
  const auto decoded = DecodeAnimationsSection(
      ProjectSection(*theme, ThemeSection::kAnimations));
  ASSERT_TRUE(decoded.ok()) << decoded.status();
  const auto& show = decoded->at("controls.show");
  EXPECT_EQ(show.duration_ms, 250);
  ASSERT_NE(show.tv, nullptr);
  EXPECT_EQ(show.tv->duration_ms, 360);
  ASSERT_EQ(show.tv->tracks.size(), 1U);
  ASSERT_TRUE(show.tv->tracks[0].bottom_height.has_value());
  EXPECT_DOUBLE_EQ(show.tv->tracks[0].bottom_height->extra_px, 45);
  const auto reduced = Resolve(true);
  ASSERT_NE(reduced, nullptr);
  EXPECT_EQ(reduced->animations.at("controls.show").duration_ms, 1);
  EXPECT_EQ(reduced->animations.at("controls.show").tv, nullptr);

  Set("/animations/controls.show/tv/tracks/0/keyframes/1/value", "[0,1]");
  Rejected("theme.animation.rest");
}

TEST_F(AnimationTest, MorphsNeedMatchingTopology) {
  svgs_["icons/play.svg"] = Svg(3);
  svgs_["icons/pause.svg"] = Svg(3);
  EXPECT_FALSE(HasErrors(Validate()));
  svgs_["icons/pause.svg"] = Svg(4);
  const std::string text = Rejected("theme.animation.topology");
  EXPECT_TRUE(absl::StrContains(text, "part glyph"));
  svgs_["icons/pause.svg"] = Svg(3, false);
  Rejected("theme.animation.topology");
  svgs_["icons/pause.svg"] = R"(<svg viewBox="0 0 24 24"><path id="other" )"
                             R"(d="M 1 1 L 5 1 L 5 5 Z"/></svg>)";
  Rejected("theme.animation.topology");
}

TEST_F(AnimationTest, AMorphingPartHasAtMostTwoHundredAndFiftySixSegments) {
  svgs_["icons/play.svg"] = Svg(256);
  svgs_["icons/pause.svg"] = Svg(256);
  EXPECT_FALSE(HasErrors(Validate()));
  svgs_["icons/play.svg"] = Svg(257);
  svgs_["icons/pause.svg"] = Svg(257);
  Rejected("theme.animation.morph.limit");
}

TEST_F(AnimationTest, TargetsStayWithinTheirSlot) {
  const std::string track =
      R"({"target":"%s","property":"opacity","keyframes":[)"
      R"({"at":0,"value":1},{"at":1,"value":1}]})";
  for (const std::string_view target :
       {"region.bottom", "items", "knob", "decoration.ghost", "icon.ghost",
        "region.nowhere", "icon.a.b", "preview"}) {
    manifest_ =
        Parse(ReadText(absl::StrCat(LUX_THEME_FIXTURES, "/slate.theme.json")));
    std::string json = track;
    json.replace(json.find("%s"), 2, target);
    Set("/animations/playPause/tracks/0", json);
    svgs_["icons/play.svg"] = Svg(3);
    svgs_["icons/pause.svg"] = Svg(3);
    EXPECT_TRUE(HasRule(Validate(), "theme.animation.target")) << target;
  }
}

TEST_F(AnimationTest, VectorPropertiesNeedVectorTargets) {
  Set("/animations/controls.show/tracks/0",
      R"({"target":"region.bottom","property":"trim","keyframes":[)"
      R"({"at":0,"value":[0,0]},{"at":1,"value":[0,1]}]})");
  Rejected("theme.animation.target");
}

TEST_F(AnimationTest, TwoTracksMayNotAnimateTheSamePropertyOfOneTarget) {
  Set("/animations/controls.show/tracks/1",
      R"({"target":"region.bottom","property":"opacity","keyframes":[)"
      R"({"at":0,"value":0},{"at":1,"value":1}]})");
  Rejected("theme.animation.track");
}

TEST_F(AnimationTest, TransitionsEndAtRestWhereTheStateIsDrawn) {
  Set("/animations/playPause/tracks/0",
      R"({"target":"icon","property":"scale","keyframes":[)"
      R"({"at":0,"value":[1,1]},{"at":1,"value":[1.2,1]}]})");
  Rejected("theme.animation.rest");
  Set("/animations/playPause/tracks/0",
      R"({"target":"icon","property":"rotate","keyframes":[)"
      R"({"at":0,"value":10},{"at":1,"value":360}]})");
  Rejected("theme.animation.rest");
  Set("/animations/playPause/tracks/0",
      R"({"target":"icon","property":"rotate","keyframes":[)"
      R"({"at":0,"value":0},{"at":1,"value":720}]})");
  EXPECT_FALSE(HasErrors(Validate()));
  Set("/animations/playPause/tracks/0",
      R"({"target":"icon","property":"path","keyframes":[)"
      R"({"at":0,"value":"pause"},{"at":1,"value":"play"}]})");
  Rejected("theme.animation.rest");
}

TEST_F(AnimationTest, StatesThatAreNotDrawnMayEndAnywhere) {
  Set("/animations/controls.hide/tracks/0",
      R"({"target":"region.bottom","property":"opacity","keyframes":[)"
      R"({"at":0,"value":0.3},{"at":1,"value":0}]})");
  EXPECT_FALSE(HasErrors(Validate()));
  Set("/animations/controls.show/tracks/0",
      R"({"target":"region.bottom","property":"opacity","keyframes":[)"
      R"({"at":0,"value":0},{"at":1,"value":0.5}]})");
  Rejected("theme.animation.rest");
}

TEST_F(AnimationTest, VolumeMorphsOnlyBetweenFromAndTo) {
  Set("/animations/volume",
      R"({"duration_ms":180,"tracks":[{"target":"icon","property":"path",)"
      R"("keyframes":[{"at":0,"value":"from"},{"at":1,"value":"to"}]}]})");
  EXPECT_FALSE(HasErrors(Validate()));
  Set("/animations/volume/tracks/0/keyframes/0/value", R"("volume_low")");
  Rejected("theme.animation.source");
}

TEST_F(AnimationTest, FromAndToNeedAnIconInTheSlot) {
  Set("/animations/scrub",
      R"({"duration_ms":120,"tracks":[{"target":"knob","property":"path",)"
      R"("keyframes":[{"at":0,"value":"from"},{"at":1,"value":"to"}]}]})");
  Rejected("theme.animation.target");
}

TEST_F(AnimationTest, ReducedVariantsCannotMove) {
  Set("/animations/controls.show/reduced/tracks/0",
      R"({"target":"region.bottom","property":"translate","keyframes":[)"
      R"({"at":0,"value":[0,0.5]},{"at":1,"value":[0,0]}]})");
  Rejected("theme.animation.reduced");
}

TEST_F(AnimationTest, TransitionDelayAndDurationTotalAtMostTwoSeconds) {
  Set("/animations/playPause/duration_ms", "1500");
  Set("/animations/playPause/delay_ms", "500");
  EXPECT_FALSE(HasErrors(Validate()));
  Set("/animations/playPause/delay_ms", "501");
  Rejected("theme.animation.timing");
}

TEST_F(AnimationTest, SpringsSampleTheSameGoldenValuesOnEveryBuild) {
  const std::vector<double> samples = SampleSpring(320, 24, 1);
  ASSERT_EQ(samples.size(), kMaxSpringSamples);
  EXPECT_EQ(samples.front(), 0);
  EXPECT_EQ(samples.back(), 1);
  EXPECT_DOUBLE_EQ(samples[1], 0.012727);
  EXPECT_DOUBLE_EQ(samples[8], 0.462533);
  EXPECT_DOUBLE_EQ(samples[20], 1.02193);
  EXPECT_DOUBLE_EQ(samples[32], 1.038462);
  EXPECT_DOUBLE_EQ(samples[62], 0.998864);
  const std::vector<double> bouncy = SampleSpring(100, 10, 1);
  EXPECT_DOUBLE_EQ(bouncy[20], 1.123025);
  const std::vector<double> overdamped = SampleSpring(100, 40, 1);
  EXPECT_DOUBLE_EQ(overdamped[20], 0.88325);
  EXPECT_LE(*std::ranges::max_element(overdamped), 1.0);
  const std::vector<double> critical = SampleSpring(100, 20, 1);
  EXPECT_LE(*std::ranges::max_element(critical), 1.0);
  EXPECT_EQ(critical.back(), 1);
}

TEST_F(AnimationTest, BezierEasingFollowsTheCurve) {
  const std::array<double, 4> linear = {0, 0, 1, 1};
  EXPECT_NEAR(EvaluateBezier(linear, 0.3), 0.3, 1e-9);
  const std::array<double, 4> ease = {0.25, 0.1, 0.25, 1};
  EXPECT_NEAR(EvaluateBezier(ease, 0.5), 0.8024, 1e-3);
  EXPECT_EQ(EvaluateBezier(ease, 0), 0);
  EXPECT_EQ(EvaluateBezier(ease, 1), 1);
  const ResolvedEasing samples{.kind = EasingKind::kSamples,
                               .curve = {0, 0, 1, 1},
                               .samples = {0, 0.5, 1}};
  EXPECT_NEAR(EvaluateEasing(samples, 0.25), 0.25, 1e-9);
  EXPECT_NEAR(EvaluateEasing(samples, 0.75), 0.75, 1e-9);
}

TEST_F(AnimationTest, ResolvesEachAnimationIntoExplicitForms) {
  Set("/animations/playPause/tracks/0/keyframes/0/easing",
      R"({"spring":{"stiffness":320,"damping":24}})");
  const std::shared_ptr<const ResolvedTheme> theme = Resolve();
  ASSERT_NE(theme, nullptr);
  const ResolvedAnimation& morph = theme->animations.at("playPause");
  EXPECT_FALSE(morph.is_loop);
  EXPECT_EQ(morph.duration_ms, 200);
  ASSERT_EQ(morph.tracks.size(), 1U);
  const ResolvedTrack& track = morph.tracks.front();
  EXPECT_EQ(track.property, AnimationProperty::kPath);
  ASSERT_EQ(track.keyframes.size(), 2U);
  EXPECT_EQ(track.keyframes[0].source, "play");
  EXPECT_EQ(track.keyframes[0].easing.kind, EasingKind::kSamples);
  EXPECT_EQ(track.keyframes[0].easing.samples.size(), kMaxSpringSamples);
  const ResolvedAnimation& show = theme->animations.at("controls.show");
  const ResolvedKeyframe& eased = show.tracks.at(1).keyframes.front();
  EXPECT_EQ(eased.easing.kind, EasingKind::kCurve);
  const ResolvedAnimation& spinner = theme->animations.at("loading");
  EXPECT_TRUE(spinner.is_loop);
  EXPECT_EQ(spinner.tracks.size(), 2U);
}

TEST_F(AnimationTest, ReducedMotionPlaysTheReducedVariantOrNothing) {
  const std::shared_ptr<const ResolvedTheme> reduced = Resolve(true);
  ASSERT_NE(reduced, nullptr);
  EXPECT_FALSE(reduced->animations.contains("playPause"));
  const ResolvedAnimation& show = reduced->animations.at("controls.show");
  EXPECT_EQ(show.duration_ms, 120);
  ASSERT_EQ(show.tracks.size(), 1U);
  EXPECT_EQ(show.tracks.front().property, AnimationProperty::kOpacity);
  const ResolvedAnimation& loading = reduced->animations.at("loading");
  EXPECT_TRUE(loading.alternate);
  EXPECT_EQ(loading.duration_ms, 1600);
}

TEST_F(AnimationTest, AFlashingLoopIsRejectedAtFourFlashesASecond) {
  Set("/animations/loading",
      absl::StrCat(R"({"duration_ms":250,"tracks":[)", kFlashTrack, "]}"));
  Set("/animations/buffering/reduced",
      R"({"duration_ms":1000,"tracks":[{"target":"icon","property":"opacity",)"
      R"("keyframes":[{"at":0,"value":1},{"at":1,"value":0.4}]}]})");
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(Create(diagnostics), nullptr);
  EXPECT_TRUE(HasRule(diagnostics, "theme.animation.flash"))
      << Describe(diagnostics);
}

TEST_F(AnimationTest, ALoopAtThreeFlashesASecondPasses) {
  Set("/animations/loading",
      absl::StrCat(R"({"duration_ms":334,"tracks":[)", kFlashTrack, "]}"));
  std::vector<Diagnostic> diagnostics;
  EXPECT_NE(Create(diagnostics), nullptr) << Describe(diagnostics);
}

TEST_F(AnimationTest, AFlashingTransitionIsRejected) {
  std::string keyframes;
  for (int index = 0; index <= 8; ++index) {
    keyframes += absl::StrCat(index == 0 ? "" : ",", R"({"at":)", index / 8.0,
                              R"(,"value":)", index % 2 == 0 ? 1 : 0, "}");
  }
  Set("/animations/playPause/tracks/0",
      absl::StrCat(R"({"target":"icon","property":"opacity","keyframes":[)",
                   keyframes, "]}"));
  Set("/animations/playPause/duration_ms", "800");
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(Create(diagnostics), nullptr);
  EXPECT_TRUE(HasRule(diagnostics, "theme.animation.flash"));
  Set("/animations/playPause/duration_ms", "2000");
  diagnostics.clear();
  EXPECT_NE(Create(diagnostics), nullptr) << Describe(diagnostics);
}

TEST_F(AnimationTest, AColourFlashIsRejectedAtLuminanceSwings) {
  colours_["color.text.secondary"] = Quote("#d0d0d0");
  Set("/animations/loading",
      R"({"duration_ms":250,"tracks":[{"target":"icon","property":"fill",)"
      R"("keyframes":[{"at":0,"value":"{color.text.primary}"},)"
      R"({"at":0.5,"value":"{color.surface.elevated}"},)"
      R"({"at":1,"value":"{color.text.primary}"}]}]})");
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(Create(diagnostics), nullptr);
  EXPECT_TRUE(HasRule(diagnostics, "theme.animation.flash") ||
              HasRule(diagnostics, "theme.animation.contrast"))
      << Describe(diagnostics);
}

TEST_F(AnimationTest, AnAlphaFlashIsRejected) {
  colours_["color.border.subtle"] =
      R"({"colorSpace":"srgb","components":[1,1,1],"alpha":0})";
  colours_["color.text.primary"] = Quote("#ffffff");
  Set("/animations/loading",
      R"({"duration_ms":250,"tracks":[{"target":"icon","property":"fill",)"
      R"("keyframes":[{"at":0,"value":"{color.border.subtle}"},)"
      R"({"at":0.5,"value":"{color.text.primary}"},)"
      R"({"at":1,"value":"{color.border.subtle}"}]}]})");
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(Create(diagnostics), nullptr);
  EXPECT_TRUE(HasRule(diagnostics, "theme.animation.flash") ||
              HasRule(diagnostics, "theme.animation.contrast"))
      << Describe(diagnostics);
}

TEST_F(AnimationTest, AnEasingThatBendsTooSharplyIsRejected) {
  Set("/animations/playPause/tracks/0",
      R"({"target":"icon","property":"fill","keyframes":[)"
      R"({"at":0,"value":"{color.surface.base}","easing":[0,2,0,-1]},)"
      R"({"at":1,"value":"{color.text.primary}"}]})");
  std::vector<Diagnostic> diagnostics;
  Create(diagnostics);
  EXPECT_FALSE(diagnostics.empty());
}

TEST_F(AnimationTest, LoopColoursNeedGraphicContrast) {
  Set("/animations/loading",
      R"({"duration_ms":1200,"tracks":[{"target":"icon","property":"stroke",)"
      R"("keyframes":[{"at":0,"value":"{color.text.primary}"},)"
      R"({"at":1,"value":"{color.surface.elevated}"}]}]})");
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(Create(diagnostics), nullptr);
  EXPECT_TRUE(HasRule(diagnostics, "theme.animation.contrast"))
      << Describe(diagnostics);
}

TEST_F(AnimationTest, KeyframeTokensMustExistAndHaveTheRightType) {
  Set("/animations/loading",
      R"({"duration_ms":1200,"tracks":[{"target":"icon","property":"fill",)"
      R"("keyframes":[{"at":0,"value":"{color.text.primary}"},)"
      R"({"at":1,"value":"{color.nowhere}"}]}]})");
  std::vector<Diagnostic> diagnostics;
  EXPECT_EQ(Create(diagnostics), nullptr);
  EXPECT_TRUE(HasRule(diagnostics, "theme.animation.token"));
  Set("/animations/loading",
      R"({"duration_ms":1200,"tracks":[{"target":"icon","property":"rotate",)"
      R"("keyframes":[{"at":0,"value":0,"easing":"{color.text.primary}"},)"
      R"({"at":1,"value":360}]}]})");
  diagnostics.clear();
  EXPECT_EQ(Create(diagnostics), nullptr);
  EXPECT_TRUE(HasRule(diagnostics, "theme.animation.token"));
}

double MaximumColourError(const ResolvedTrack& track, const Colour& from,
                          const Colour& to, Palette palette,
                          const ResolvedEasing& easing) {
  double worst = 0;
  const ResolvedKeyframe& first = track.keyframes.front();
  const ResolvedKeyframe& last = track.keyframes.back();
  for (int step = 0; step <= 400; ++step) {
    const double position = step / 400.0;
    size_t index = 0;
    while (index + 2 < track.keyframes.size() &&
           position > track.keyframes[index + 1].offset) {
      ++index;
    }
    const ResolvedKeyframe& low = track.keyframes[index];
    const ResolvedKeyframe& high = track.keyframes[index + 1];
    const double local = (position - low.offset) / (high.offset - low.offset);
    const Rgba interpolated{
        .red = low.colour.red + ((high.colour.red - low.colour.red) * local),
        .green =
            low.colour.green + ((high.colour.green - low.colour.green) * local),
        .blue =
            low.colour.blue + ((high.colour.blue - low.colour.blue) * local),
        .alpha = 1};
    const double progress =
        std::clamp(EvaluateEasing(easing, position), 0.0, 1.0);
    const Rgba exact = MapColour(MixOklch(from, to, progress), palette);
    worst = std::max(worst, DeltaEok(exact, interpolated, palette));
  }
  EXPECT_EQ(first.offset, 0);
  EXPECT_EQ(last.offset, 1);
  return worst;
}

TEST_F(AnimationTest, ColourTracksStayWithinTheToleranceOfTheOklchPath) {
  colours_["color.text.secondary"] =
      R"({"colorSpace":"oklch","components":[0.8,0.16,30]})";
  colours_["color.text.primary"] =
      R"({"colorSpace":"oklch","components":[0.95,0.12,250]})";
  Set("/animations/loading",
      R"({"duration_ms":1200,"tracks":[{"target":"icon","property":"stroke",)"
      R"("keyframes":[{"at":0,"value":"{color.text.secondary}"},)"
      R"({"at":1,"value":"{color.text.primary}"}]}]})");
  const Colour from{
      .space = ColourSpace::kOklch, .components = {0.8, 0.16, 30}, .alpha = 1};
  const Colour to{.space = ColourSpace::kOklch,
                  .components = {0.95, 0.12, 250},
                  .alpha = 1};
  for (const Palette palette :
       {Palette::kSrgb, Palette::kDisplayP3, Palette::kRec2020}) {
    const std::shared_ptr<const ResolvedTheme> theme = Resolve(false, palette);
    ASSERT_NE(theme, nullptr);
    const ResolvedTrack& track = theme->animations.at("loading").tracks.front();
    EXPECT_GT(track.keyframes.size(), 2U);
    EXPECT_LE(MaximumColourError(track, from, to, palette, ResolvedEasing{}),
              kColourTolerance)
        << PaletteName(palette);
  }
}

TEST_F(AnimationTest, ColourTracksFoldTheirEasingIntoTheSamples) {
  colours_["color.text.secondary"] =
      R"({"colorSpace":"oklch","components":[0.8,0.16,30]})";
  colours_["color.text.primary"] =
      R"({"colorSpace":"oklch","components":[0.95,0.12,250]})";
  Set("/animations/loading",
      R"({"duration_ms":1200,"tracks":[{"target":"icon","property":"stroke",)"
      R"("keyframes":[{"at":0,"value":"{color.text.secondary}",)"
      R"("easing":{"spring":{"stiffness":200,"damping":12}}},)"
      R"({"at":1,"value":"{color.text.primary}"}]}]})");
  const std::shared_ptr<const ResolvedTheme> theme = Resolve();
  ASSERT_NE(theme, nullptr);
  const ResolvedTrack& track = theme->animations.at("loading").tracks.front();
  for (const ResolvedKeyframe& keyframe : track.keyframes) {
    EXPECT_EQ(keyframe.easing.kind, EasingKind::kLinear);
  }
  ResolvedEasing spring;
  spring.kind = EasingKind::kSamples;
  spring.samples = SampleSpring(200, 12, 1);
  const Colour from{
      .space = ColourSpace::kOklch, .components = {0.8, 0.16, 30}, .alpha = 1};
  const Colour to{.space = ColourSpace::kOklch,
                  .components = {0.95, 0.12, 250},
                  .alpha = 1};
  EXPECT_LE(MaximumColourError(track, from, to, Palette::kSrgb, spring),
            kColourTolerance);
}

TEST_F(AnimationTest, ResolutionIsDeterministic) {
  const std::shared_ptr<const ResolvedTheme> first = Resolve();
  const std::shared_ptr<const ResolvedTheme> second = Resolve();
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  ASSERT_EQ(first->animations.size(), second->animations.size());
  for (const auto& [slot, animation] : first->animations) {
    const ResolvedAnimation& other = second->animations.at(slot);
    ASSERT_EQ(animation.tracks.size(), other.tracks.size());
    for (size_t index = 0; index < animation.tracks.size(); ++index) {
      ASSERT_EQ(animation.tracks[index].keyframes.size(),
                other.tracks[index].keyframes.size());
    }
  }
}

std::string Loop(const std::string& tracks,
                 const std::string& duration = "1200",
                 const std::string& extra = "") {
  return absl::StrCat(R"({"duration_ms":)", duration, R"(,"tracks":[)", tracks,
                      "]", extra, "}");
}

std::string Transition(const std::string& duration,
                       const std::string& extra = "") {
  return Loop(R"({"target":"icon","property":"opacity","keyframes":[)"
              R"({"at":0,"value":1},{"at":1,"value":1}]})",
              duration, extra);
}

std::string Track(const std::string& property, const std::string& value,
                  const std::string& extra = "") {
  return absl::StrCat(R"({"target":"icon","property":")", property, R"(",)",
                      extra, R"("keyframes":[{"at":0,"value":)", value,
                      R"(},{"at":1,"value":)", value, "}]}");
}

std::string Eased(const std::string& easing) {
  return absl::StrCat(R"({"target":"icon","property":"rotate","keyframes":[)",
                      R"({"at":0,"value":0,"easing":)", easing,
                      R"(},{"at":1,"value":360}]})");
}

std::string Spring(const std::string& stiffness, const std::string& damping,
                   const std::string& mass) {
  return Eased(absl::StrCat(R"({"spring":{"stiffness":)", stiffness,
                            R"(,"damping":)", damping, R"(,"mass":)", mass,
                            "}}"));
}

std::string Offsets(const std::vector<std::string>& offsets) {
  std::string keyframes;
  for (const std::string& offset : offsets) {
    absl::StrAppend(&keyframes, keyframes.empty() ? "" : ",", R"({"at":)",
                    offset, R"(,"value":1})");
  }
  return absl::StrCat(R"({"target":"icon","property":"opacity","keyframes":[)",
                      keyframes, "]}");
}

std::string EvenKeyframes(size_t count) {
  std::vector<std::string> offsets;
  offsets.reserve(count);
  for (size_t index = 0; index < count; ++index) {
    offsets.push_back(absl::StrCat(static_cast<double>(index) /
                                   static_cast<double>(count - 1)));
  }
  return Offsets(offsets);
}

std::string StopTracks(size_t count) {
  std::string tracks;
  for (size_t index = 0; index < count; ++index) {
    const std::string stop = absl::StrCat(R"("stop":)", index % 8, ",");
    std::string track = Track("opacity", "1");
    if (index < 8) {
      track = Track("stop_offset", "0", stop);
    } else if (index < 16) {
      track = Track("stop_color", R"("{color.text.primary}")", stop);
    }
    absl::StrAppend(&tracks, index == 0 ? "" : ",", track);
  }
  return tracks;
}

struct Bound {
  std::string name;
  std::string slot;
  std::string rule;
  std::string at_limit;
  std::string past_limit;
};

Bound ValueBound(const std::string& name, const std::string& property,
                 const std::string& at_limit, const std::string& past_limit,
                 const std::string& extra = "") {
  return {.name = name,
          .slot = "loading",
          .rule = "theme.animation.value",
          .at_limit = Loop(Track(property, at_limit, extra)),
          .past_limit = Loop(Track(property, past_limit, extra))};
}

Bound OptionBound(const std::string& name, const std::string& rule,
                  const std::string& at_limit, const std::string& past_limit) {
  return {.name = name,
          .slot = "loading",
          .rule = rule,
          .at_limit = Loop(at_limit),
          .past_limit = Loop(past_limit)};
}

Bound TimingBound(const std::string& name, const std::string& slot,
                  const std::string& at_limit, const std::string& past_limit) {
  return {.name = name,
          .slot = slot,
          .rule = "theme.animation.timing",
          .at_limit = at_limit,
          .past_limit = past_limit};
}

std::vector<Bound> ValueBounds() {
  const std::string stop = R"("stop":0,)";
  return {
      ValueBound("OpacityMinimum", "opacity", "0", "-0.001"),
      ValueBound("OpacityMaximum", "opacity", "1", "1.001"),
      ValueBound("TranslateXMinimum", "translate", "[-2,0]", "[-2.001,0]"),
      ValueBound("TranslateXMaximum", "translate", "[2,0]", "[2.001,0]"),
      ValueBound("TranslateYMinimum", "translate", "[0,-2]", "[0,-2.001]"),
      ValueBound("TranslateYMaximum", "translate", "[0,2]", "[0,2.001]"),
      ValueBound("ScaleXMinimum", "scale", "[0,1]", "[-0.001,1]"),
      ValueBound("ScaleXMaximum", "scale", "[4,1]", "[4.001,1]"),
      ValueBound("ScaleYMinimum", "scale", "[1,0]", "[1,-0.001]"),
      ValueBound("ScaleYMaximum", "scale", "[1,4]", "[1,4.001]"),
      ValueBound("RotateMinimum", "rotate", "-1080", "-1080.001"),
      ValueBound("RotateMaximum", "rotate", "1080", "1080.001"),
      ValueBound("TrimStartMinimum", "trim", "[0,1]", "[-0.001,1]"),
      ValueBound("TrimStartMaximum", "trim", "[1,1]", "[1.001,1]"),
      ValueBound("TrimEndMinimum", "trim", "[0,0]", "[0,-0.001]"),
      ValueBound("TrimEndMaximum", "trim", "[0,1]", "[0,1.001]"),
      ValueBound("DashOffsetMinimum", "dash_offset", "-1000", "-1000.001"),
      ValueBound("DashOffsetMaximum", "dash_offset", "1000", "1000.001"),
      ValueBound("StopOffsetMinimum", "stop_offset", "0", "-0.001", stop),
      ValueBound("StopOffsetMaximum", "stop_offset", "1", "1.001", stop),
  };
}

std::vector<Bound> OptionBounds() {
  const auto origin = [](const std::string& value) {
    return Track("opacity", "1", absl::StrCat(R"("origin":)", value, ","));
  };
  const auto stop = [](const std::string& value) {
    return Track("stop_offset", "0", absl::StrCat(R"("stop":)", value, ","));
  };
  const auto stagger = [](const std::string& value) {
    return Track("opacity", "1", absl::StrCat(R"("stagger_ms":)", value, ","));
  };
  const std::string origin_rule = "theme.animation.origin";
  const std::string stop_rule = "theme.animation.stop";
  const std::string stagger_rule = "theme.animation.stagger";
  return {
      OptionBound("OriginXMinimum", origin_rule, origin("[0,0.5]"),
                  origin("[-0.001,0.5]")),
      OptionBound("OriginXMaximum", origin_rule, origin("[1,0.5]"),
                  origin("[1.001,0.5]")),
      OptionBound("OriginYMinimum", origin_rule, origin("[0.5,0]"),
                  origin("[0.5,-0.001]")),
      OptionBound("OriginYMaximum", origin_rule, origin("[0.5,1]"),
                  origin("[0.5,1.001]")),
      OptionBound("StopIndexMinimum", stop_rule, stop("0"), stop("-1")),
      OptionBound("StopIndexMaximum", stop_rule, stop("7"), stop("8")),
      OptionBound("StaggerMinimum", stagger_rule, stagger("0"), stagger("-1")),
      OptionBound("StaggerMaximum", stagger_rule, stagger("200"),
                  stagger("201")),
  };
}

std::vector<Bound> EasingBounds() {
  const std::string rule = "theme.animation.easing";
  const auto bound = [&rule](const std::string& name,
                             const std::string& at_limit,
                             const std::string& past_limit) {
    return OptionBound(name, rule, at_limit, past_limit);
  };
  return {
      bound("BezierX1Minimum", Eased("[0,0,1,1]"), Eased("[-0.001,0,1,1]")),
      bound("BezierX1Maximum", Eased("[1,0,1,1]"), Eased("[1.001,0,1,1]")),
      bound("BezierY1Minimum", Eased("[0,-1,1,1]"), Eased("[0,-1.001,1,1]")),
      bound("BezierY1Maximum", Eased("[0,2,1,1]"), Eased("[0,2.001,1,1]")),
      bound("BezierX2Minimum", Eased("[0,0,0,1]"), Eased("[0,0,-0.001,1]")),
      bound("BezierX2Maximum", Eased("[0,0,1,1]"), Eased("[0,0,1.001,1]")),
      bound("BezierY2Minimum", Eased("[0,0,1,-1]"), Eased("[0,0,1,-1.001]")),
      bound("BezierY2Maximum", Eased("[0,0,1,2]"), Eased("[0,0,1,2.001]")),
      bound("SpringStiffnessMinimum", Spring("1", "10", "1"),
            Spring("0.999", "10", "1")),
      bound("SpringStiffnessMaximum", Spring("1000", "10", "1"),
            Spring("1000.001", "10", "1")),
      bound("SpringDampingMinimum", Spring("100", "1", "1"),
            Spring("100", "0.999", "1")),
      bound("SpringDampingMaximum", Spring("100", "100", "1"),
            Spring("100", "100.001", "1")),
      bound("SpringMassMinimum", Spring("100", "10", "0.1"),
            Spring("100", "10", "0.099")),
      bound("SpringMassMaximum", Spring("100", "10", "10"),
            Spring("100", "10", "10.001")),
  };
}

std::vector<Bound> CountBounds() {
  const std::string keyframe = "theme.animation.keyframe";
  const std::string track = "theme.animation.track";
  return {
      OptionBound("KeyframesMinimum", keyframe, EvenKeyframes(2),
                  Offsets({"0"})),
      OptionBound("KeyframesMaximum", keyframe, EvenKeyframes(16),
                  EvenKeyframes(17)),
      OptionBound("FirstOffset", keyframe, Offsets({"0", "1"}),
                  Offsets({"0.001", "1"})),
      OptionBound("LastOffset", keyframe, Offsets({"0", "1"}),
                  Offsets({"0", "0.999"})),
      OptionBound("OffsetBelowZero", keyframe, Offsets({"0", "1"}),
                  Offsets({"-0.001", "1"})),
      OptionBound("OffsetAboveOne", keyframe, Offsets({"0", "1"}),
                  Offsets({"0", "1.001"})),
      OptionBound("OffsetsRise", keyframe, Offsets({"0", "0.5", "0.501", "1"}),
                  Offsets({"0", "0.5", "0.5", "1"})),
      OptionBound("TracksMinimum", track, StopTracks(1), ""),
      OptionBound("TracksMaximum", track, StopTracks(16), StopTracks(17)),
  };
}

std::vector<Bound> TimingBounds() {
  const std::string track = Track("opacity", "1");
  const auto loop = [&track](const std::string& duration) {
    return Loop(track, duration);
  };
  const auto delayed = [](const std::string& duration,
                          const std::string& delay) {
    return Transition(duration, absl::StrCat(R"(,"delay_ms":)", delay));
  };
  const auto reduced_transition = [](const std::string& duration) {
    return Transition("500",
                      absl::StrCat(R"(,"reduced":)", Transition(duration)));
  };
  const auto reduced_loop = [&track](const std::string& duration) {
    return Loop(track, "1200",
                absl::StrCat(R"(,"reduced":)", Loop(track, duration)));
  };
  return {
      TimingBound("TransitionMinimum", "playPause", Transition("1"),
                  Transition("0")),
      TimingBound("TransitionMaximum", "playPause", Transition("2000"),
                  Transition("2001")),
      TimingBound("DelayMinimum", "playPause", delayed("500", "0"),
                  delayed("500", "-1")),
      TimingBound("DelayMaximum", "playPause", delayed("500", "1000"),
                  delayed("500", "1001")),
      TimingBound("DelayAndDurationTotal", "playPause", delayed("1000", "1000"),
                  delayed("1001", "1000")),
      TimingBound("LoopMinimum", "loading", loop("250"), loop("249")),
      TimingBound("LoopMaximum", "loading", loop("10000"), loop("10001")),
      TimingBound("ReducedTransitionMinimum", "playPause",
                  reduced_transition("1"), reduced_transition("0")),
      TimingBound("ReducedTransitionMaximum", "playPause",
                  reduced_transition("200"), reduced_transition("201")),
      TimingBound("ReducedLoopMinimum", "loading", reduced_loop("1000"),
                  reduced_loop("999")),
      TimingBound("ReducedLoopMaximum", "loading", reduced_loop("10000"),
                  reduced_loop("10001")),
  };
}

class AnimationBoundTest : public AnimationTest,
                           public testing::WithParamInterface<Bound> {};

TEST_P(AnimationBoundTest, PassesAtTheLimitAndFailsPastIt) {
  const Bound& bound = GetParam();
  const std::string pointer = absl::StrCat("/animations/", bound.slot);
  Set(pointer, bound.at_limit);
  const std::vector<Diagnostic> diagnostics = Validate();
  EXPECT_FALSE(HasErrors(diagnostics)) << Describe(diagnostics);
  Set(pointer, bound.past_limit);
  Rejected(bound.rule);
}

std::string BoundName(const testing::TestParamInfo<Bound>& info) {
  return info.param.name;
}

INSTANTIATE_TEST_SUITE_P(Values, AnimationBoundTest,
                         testing::ValuesIn(ValueBounds()), BoundName);
INSTANTIATE_TEST_SUITE_P(Options, AnimationBoundTest,
                         testing::ValuesIn(OptionBounds()), BoundName);
INSTANTIATE_TEST_SUITE_P(Easings, AnimationBoundTest,
                         testing::ValuesIn(EasingBounds()), BoundName);
INSTANTIATE_TEST_SUITE_P(Counts, AnimationBoundTest,
                         testing::ValuesIn(CountBounds()), BoundName);
INSTANTIATE_TEST_SUITE_P(Timings, AnimationBoundTest,
                         testing::ValuesIn(TimingBounds()), BoundName);

std::string OpacityTrack(const std::vector<std::string>& values) {
  std::string keyframes;
  for (size_t index = 0; index < values.size(); ++index) {
    absl::StrAppend(
        &keyframes, index == 0 ? "" : ",", R"({"at":)",
        static_cast<double>(index) / static_cast<double>(values.size() - 1),
        R"(,"value":)", values[index], "}");
  }
  return absl::StrCat(R"({"target":"icon","property":"opacity","keyframes":[)",
                      keyframes, "]}");
}

class AnimationFlashTest : public AnimationTest {
 protected:
  bool Flashes(const std::string& slot, const std::string& animation) {
    Set(absl::StrCat("/animations/", slot), animation);
    std::vector<Diagnostic> diagnostics;
    const bool created = Create(diagnostics) != nullptr;
    const bool flashes = HasRule(diagnostics, "theme.animation.flash");
    EXPECT_NE(created, flashes) << Describe(diagnostics);
    return flashes;
  }
};

TEST_F(AnimationFlashTest, ATransitionMayFlashThreeTimesButNotFour) {
  EXPECT_FALSE(
      Flashes("playPause",
              Loop(OpacityTrack({"1", "0", "1", "0", "1", "0", "1"}), "900")));
  EXPECT_TRUE(Flashes("playPause", Loop(OpacityTrack({"1", "0", "1", "0", "1",
                                                      "0", "1", "0", "1"}),
                                        "900")));
}

TEST_F(AnimationFlashTest, ChangesExactlyOneSecondApartAreInDifferentWindows) {
  const auto animation = [](const std::string& last_offset) {
    std::string keyframes;
    int index = 0;
    for (const std::string& offset :
         {std::string("0"), std::string("0.05"), std::string("0.1"),
          std::string("0.15"), std::string("0.2"), std::string("0.25"),
          std::string("0.3"), std::string("0.35"), last_offset,
          std::string("1")}) {
      const bool lit = index == 9 || index % 2 == 0;
      absl::StrAppend(&keyframes, index == 0 ? "" : ",", R"({"at":)", offset,
                      R"(,"value":)", lit ? "1" : "0", "}");
      ++index;
    }
    return Loop(
        absl::StrCat(R"({"target":"icon","property":"opacity","keyframes":[)",
                     keyframes, "]}"),
        "2000");
  };
  EXPECT_FALSE(Flashes("playPause", animation("0.55")));
  EXPECT_TRUE(Flashes("playPause", animation("0.5495")));
}

TEST_F(AnimationFlashTest, AnAlternatingLoopCountsBothDirections) {
  const std::string track = OpacityTrack({"1", "0", "1", "0", "1", "0", "1"});
  const std::string alternate = R"(,"direction":"alternate")";
  EXPECT_FALSE(Flashes("loading", Loop(track, "1000", alternate)));
  EXPECT_TRUE(Flashes("loading", Loop(track, "750", alternate)));
}

TEST_F(AnimationFlashTest, ASwingOfExactlyOneTenthIsAFlash) {
  for (const auto& [low, high] :
       std::vector<std::pair<std::string, std::string>>{
           {"0", "0.1"}, {"0.2", "0.3"}, {"0.9", "1"}}) {
    EXPECT_TRUE(Flashes(
        "loading", Loop(OpacityTrack({high, low, high, low, high}), "500")))
        << low << " to " << high;
  }
}

TEST_F(AnimationFlashTest, ASwingUnderOneTenthIsNotAFlash) {
  EXPECT_FALSE(Flashes(
      "loading", Loop(OpacityTrack({"1", "0.901", "1", "0.901", "1"}), "500")));
}

TEST_F(AnimationFlashTest, AFlashThatPeaksBetweenSamplesCounts) {
  EXPECT_TRUE(Flashes("loading", Loop(OpacityTrack({"0", "0.1", "0"}), "250")));
}

TEST_F(AnimationFlashTest, AFlashAroundTheFirstValueCounts) {
  EXPECT_TRUE(Flashes(
      "loading",
      Loop(OpacityTrack({"0.5", "0.56", "0.5", "0.44", "0.5"}), "250")));
  EXPECT_TRUE(Flashes(
      "loading",
      Loop(OpacityTrack({"0.5", "0.44", "0.5", "0.56", "0.5"}), "250")));
}

}
}
