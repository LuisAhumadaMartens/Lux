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
#include "umbra/theme/manifest.h"
#include "umbra/theme/resolver.h"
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

TEST_F(AnimationTest, AcceptsTheExampleAnimations) {
  const std::vector<Diagnostic> diagnostics = Validate();
  EXPECT_FALSE(HasErrors(diagnostics)) << Describe(diagnostics);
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

}
}
