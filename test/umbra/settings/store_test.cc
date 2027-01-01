#include "umbra/settings/store.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/status.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/setting_types.h"
#include "umbra/settings/settings_keys.h"

namespace umbra::settings {
namespace {

using base::TaskPriority;
using base::TestTaskEnvironment;

std::vector<Store::ThemeSetting> ThemeWithRequired(
    std::vector<Store::ThemeSetting> settings, bool with_fill = true) {
  const std::array<std::pair<const char*, const char*>, 8> required{
      {{"ui.progress.rest", "buffered"},
       {"ui.progress.wake", "always"},
       {"ui.progress.knob", "always"},
       {"ui.progress.segments", "none"},
       {"ui.progress.preview", "time"},
       {"ui.time.mode", "elapsed_total"},
       {"ui.video.fill.mode", "solid"},
       {"ui.video.fill.color", "{player.video.backdrop}"}}};
  for (const auto& [key, value] : required) {
    const bool fill = std::string_view(key).starts_with("ui.video.fill.");
    const bool present = std::ranges::any_of(
        settings,
        [key](const Store::ThemeSetting& entry) { return entry.first == key; });
    if (!present && (with_fill || !fill)) {
      settings.emplace_back(key, std::string(value));
    }
  }
  return settings;
}

class StoreTest : public ::testing::Test {
 protected:
  Store store_{GetRegistry(), Platform::kLinux};
};

TEST_F(StoreTest, DefaultsComeFromTheSchema) {
  EXPECT_EQ(store_.Get(kNetworkRetryMaxAttempts), 3);
  EXPECT_EQ(store_.Get(kNetworkRetryInitialBackoffMs), absl::Milliseconds(500));
  EXPECT_EQ(store_.Get(kObservabilityLogLevel), ObservabilityLogLevel::kInfo);
  EXPECT_TRUE(store_.Get(kObservabilityLogCategories).empty());
  EXPECT_EQ(store_.Get(kPlayerEventsTimeupdateIntervalMs),
            absl::Milliseconds(250));
  EXPECT_TRUE(store_.Get(kQoeEnabled));
  EXPECT_EQ(store_.Get(kQoeSnapshotIntervalMs), 1000);
  EXPECT_EQ(store_.Get(kEngineThreadsMaxWorkers), 0);
}

TEST_F(StoreTest, ExplicitStyleValuesOverrideAuthorValuesFieldByField) {
  EXPECT_FALSE(store_.IsExplicitlySet(kTextFontSizePercent));
  EXPECT_EQ(store_.ResolveAuthorValue(kTextFontSizePercent, std::int64_t{135}),
            135);
  ASSERT_TRUE(store_.Set(Layer::kUser, kTextFontSizePercent, 100).ok());
  EXPECT_TRUE(store_.IsExplicitlySet(kTextFontSizePercent));
  EXPECT_EQ(store_.ResolveAuthorValue(kTextFontSizePercent, std::int64_t{135}),
            100);
  store_.SetUserLocked(kTextFontSizePercent, true);
  EXPECT_FALSE(store_.IsExplicitlySet(kTextFontSizePercent));
  EXPECT_EQ(store_.ResolveAuthorValue(kTextFontSizePercent, std::int64_t{135}),
            135);
  store_.SetUserLocked(kTextFontSizePercent, false);
  EXPECT_TRUE(store_.IsExplicitlySet(kTextFontSizePercent));
  EXPECT_EQ(store_.ResolveAuthorValue(kTextTextColour, std::string("#00FF00")),
            "#00FF00");
  store_.Reset(Layer::kUser, kTextFontSizePercent);
  EXPECT_FALSE(store_.IsExplicitlySet(kTextFontSizePercent));
  EXPECT_EQ(store_.ResolveAuthorValue(kTextFontSizePercent, std::int64_t{135}),
            135);
  const SettingInfo& opacity =
      store_.Schema().settings[kTextBackgroundOpacityPercent.Index()];
  EXPECT_TRUE(opacity.explicitly_set);
  EXPECT_TRUE(opacity.default_is_unset);
}

TEST_F(StoreTest, CaptionColoursRequireSixHexDigits) {
  for (const auto key :
       {kTextTextColour, kTextBackgroundColour, kTextWindowColour}) {
    ASSERT_TRUE(store_.Set(Layer::kUser, key, std::string("#aB12ef")).ok());
    for (const char* invalid :
         {"", "#123", "#12345678", "123456", "#12345g", "#12345\n"}) {
      EXPECT_TRUE(absl::IsInvalidArgument(
          store_.Set(Layer::kUser, key, std::string(invalid))))
          << invalid;
      EXPECT_EQ(store_.Get(key), "#aB12ef");
    }
  }
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.SetFromString(Layer::kUser, "text.text_colour", "#xyzxyz")));
  EXPECT_TRUE(absl::IsInvalidArgument(store_.SetTyped(
      Layer::kUser, "text.background_colour", std::string("#1122"))));
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.SetFromAssignment(Layer::kUser, "text.window_colour=#11223344")));
}

TEST_F(StoreTest, EachLayerOverridesLowerOnesAndResetRestoresTheLowerValue) {
  const Key<std::int64_t> key = kNetworkRetryMaxAttempts;
  ASSERT_TRUE(store_.Set(Layer::kPortDefault, key, 5).ok());
  EXPECT_EQ(store_.Get(key), 5);
  ASSERT_TRUE(store_.Set(Layer::kIntegrator, key, 6).ok());
  EXPECT_EQ(store_.Get(key), 6);
  ASSERT_TRUE(store_.Set(Layer::kUser, key, 7).ok());
  EXPECT_EQ(store_.Get(key), 7);
  ASSERT_TRUE(store_.Set(Layer::kSource, key, 8).ok());
  EXPECT_EQ(store_.Get(key), 8);

  store_.Reset(Layer::kSource, key);
  EXPECT_EQ(store_.Get(key), 7);
  store_.Reset(Layer::kUser, key);
  EXPECT_EQ(store_.Get(key), 6);
  store_.Reset(Layer::kIntegrator, key);
  EXPECT_EQ(store_.Get(key), 5);
  store_.Reset(Layer::kPortDefault, key);
  EXPECT_EQ(store_.Get(key), 3);
}

TEST_F(StoreTest, ThemeLayerResolvesEachKeyInPrecedenceOrder) {
  constexpr auto desktop = kUiLayoutDesktop;
  constexpr auto mobile = kUiLayoutMobile;
  ASSERT_TRUE(store_.Set(Layer::kPortDefault, desktop, "port").ok());
  ASSERT_TRUE(store_.Set(Layer::kPortDefault, mobile, "mobile-port").ok());

  const auto theme = ThemeWithRequired(
      {Store::ThemeSetting{"ui.layout.desktop", std::string("theme")}});
  ASSERT_TRUE(store_.ReplaceTheme(theme).ok());
  EXPECT_EQ(store_.Get(desktop), "theme");
  EXPECT_EQ(store_.Get(mobile), "mobile-port");
  EXPECT_FALSE(store_.TakeSnapshot().IsOverridden(desktop.Index()));

  ASSERT_TRUE(store_.Set(Layer::kIntegrator, desktop, "integrator").ok());
  EXPECT_EQ(store_.Get(desktop), "integrator");
  ASSERT_TRUE(store_.Set(Layer::kUser, desktop, "user").ok());
  EXPECT_EQ(store_.Get(desktop), "user");
  ASSERT_TRUE(store_.Set(Layer::kSource, desktop, "source").ok());
  EXPECT_EQ(store_.Get(desktop), "source");

  store_.Reset(Layer::kSource, desktop);
  store_.SetUserLocked(desktop, true);
  EXPECT_EQ(store_.Get(desktop), "integrator");
  EXPECT_TRUE(
      absl::IsInvalidArgument(store_.Set(Layer::kUser, desktop, "blocked")));
  store_.Reset(Layer::kIntegrator, desktop);
  EXPECT_EQ(store_.Get(desktop), "theme");
  store_.ClearTheme();
  EXPECT_EQ(store_.Get(desktop), "port");
}

constexpr std::string_view kThemeJson = R"({
  "ui.controls.auto_hide_ms": 4500,
  "ui.progress.knob": "never",
  "ui.progress.preview": "none",
  "ui.progress.rest": "line",
  "ui.progress.segments": "chapters",
  "ui.progress.wake": "hover",
  "ui.surface.glass.enabled": true,
  "ui.time.mode": "remaining",
  "ui.time.toggle": ["remaining", "elapsed_total"],
  "ui.video.fill.color": "#000000",
  "ui.video.fill.mode": "solid"
})";

TEST_F(StoreTest, AThemeLayerIsReadFromJsonWithTypedValues) {
  const absl::Status status = store_.ReplaceThemeJson(kThemeJson);
  ASSERT_TRUE(status.ok()) << status;
  EXPECT_EQ(store_.Get(kUiControlsAutoHideMs), absl::Milliseconds(4500));
  EXPECT_EQ(store_.Get(kUiProgressRest), UiProgressRest::kLine);
  EXPECT_TRUE(store_.Get(kUiSurfaceGlassEnabled));
  EXPECT_EQ(store_.Get(kUiTimeToggle),
            (std::vector<std::string>{"remaining", "elapsed_total"}));
}

TEST_F(StoreTest, AThemeLayerThatCannotBeReadChangesNothing) {
  ASSERT_TRUE(store_.ReplaceThemeJson(kThemeJson).ok());
  for (const std::string_view rejected :
       {"[]", "{", R"({"ui.progress.rest": 1})",
        R"({"ui.surface.glass.enabled": "true"})",
        R"({"ui.controls.auto_hide_ms": "soon"})", R"({"ui.time.toggle": [1]})",
        R"({"ui.absent": true})", R"({"ui.progress.rest": "line"})"}) {
    EXPECT_TRUE(absl::IsInvalidArgument(store_.ReplaceThemeJson(rejected)))
        << rejected;
    EXPECT_EQ(store_.Get(kUiProgressRest), UiProgressRest::kLine) << rejected;
  }
}

TEST_F(StoreTest, VideoFitFollowsTheThemeUntilAnIntegratorOrUserValueWins) {
  using Setting = Store::ThemeSetting;
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kContain);

  const auto cover =
      ThemeWithRequired({Setting{"ui.video.fit", std::string("cover")}});
  ASSERT_TRUE(store_.ReplaceTheme(cover).ok());
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kCover);

  ASSERT_TRUE(
      store_.Set(Layer::kIntegrator, kUiVideoFit, UiVideoFit::kStretch).ok());
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kStretch);
  store_.Reset(Layer::kIntegrator, kUiVideoFit);
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kCover);

  const auto bad =
      ThemeWithRequired({Setting{"ui.video.fit", std::string("fill")}});
  EXPECT_TRUE(absl::IsInvalidArgument(store_.ReplaceTheme(bad)));
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kCover);
}

TEST_F(StoreTest, AUserChoiceOfFitSurvivesAThemeSwitchAndALockBlocksIt) {
  using Setting = Store::ThemeSetting;
  const auto first =
      ThemeWithRequired({Setting{"ui.video.fit", std::string("cover")}});
  const auto second =
      ThemeWithRequired({Setting{"ui.video.fit", std::string("stretch")}});
  ASSERT_TRUE(store_.ReplaceTheme(first).ok());
  ASSERT_TRUE(store_.Set(Layer::kUser, kUiVideoFit, UiVideoFit::kContain).ok());
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kContain);

  ASSERT_TRUE(store_.ReplaceTheme(second).ok());
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kContain);
  store_.ClearTheme();
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kContain);

  store_.Reset(Layer::kUser, kUiVideoFit);
  ASSERT_TRUE(store_.ReplaceTheme(second).ok());
  ASSERT_TRUE(
      store_.Set(Layer::kIntegrator, kUiVideoFit, UiVideoFit::kCover).ok());
  store_.SetUserLocked(kUiVideoFit, true);
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.Set(Layer::kUser, kUiVideoFit, UiVideoFit::kContain)));
  EXPECT_EQ(store_.Get(kUiVideoFit), UiVideoFit::kCover);
}

TEST_F(StoreTest, AThemeMustSetTheFillModeAndTheFillColour) {
  using Setting = Store::ThemeSetting;
  const auto complete = ThemeWithRequired(
      {Setting{"ui.video.fill.mode", std::string("solid")},
       Setting{"ui.video.fill.color", std::string("#102030")}});
  ASSERT_TRUE(store_.ReplaceTheme(complete).ok());
  EXPECT_EQ(store_.Get(kUiVideoFillMode), UiVideoFillMode::kSolid);
  EXPECT_EQ(store_.Get(kUiVideoFillColor), "#102030");

  const auto without_colour = ThemeWithRequired(
      {Setting{"ui.video.fill.mode", std::string("ambient")}}, false);
  const absl::Status no_colour = store_.ReplaceTheme(without_colour);
  EXPECT_TRUE(absl::IsInvalidArgument(no_colour));
  EXPECT_NE(no_colour.message().find("ui.video.fill.color"),
            std::string_view::npos);

  const auto without_mode = ThemeWithRequired(
      {Setting{"ui.video.fill.color", std::string("#405060")}}, false);
  const absl::Status no_mode = store_.ReplaceTheme(without_mode);
  EXPECT_TRUE(absl::IsInvalidArgument(no_mode));
  EXPECT_NE(no_mode.message().find("ui.video.fill.mode"),
            std::string_view::npos);

  EXPECT_EQ(store_.Get(kUiVideoFillMode), UiVideoFillMode::kSolid);
  EXPECT_EQ(store_.Get(kUiVideoFillColor), "#102030");
}

TEST_F(StoreTest, TheFillFilterIsOptionalAndEmptyByDefault) {
  EXPECT_EQ(store_.Get(kUiVideoFillFilter), "");
  const auto theme = ThemeWithRequired(
      {Store::ThemeSetting{"ui.video.fill.filter", std::string("frost")}});
  ASSERT_TRUE(store_.ReplaceTheme(theme).ok());
  EXPECT_EQ(store_.Get(kUiVideoFillFilter), "frost");
  ASSERT_TRUE(store_.ReplaceTheme(ThemeWithRequired({})).ok());
  EXPECT_EQ(store_.Get(kUiVideoFillFilter), "");
}

TEST_F(StoreTest, TheFillDefaultsToSolidAndTheBackdropToken) {
  EXPECT_EQ(store_.Get(kUiVideoFillMode), UiVideoFillMode::kSolid);
  EXPECT_EQ(store_.Get(kUiVideoFillColor), "{player.video.backdrop}");
}

TEST_F(StoreTest, TheFillColourTakesATokenReferenceOrAHexColour) {
  for (const char* valid : {"{player.video.backdrop}", "{color.surface.base}",
                            "#000000", "#aBcDeF", "#11223344"}) {
    EXPECT_TRUE(store_.Set(Layer::kIntegrator, kUiVideoFillColor, valid).ok())
        << valid;
  }
  for (const char* invalid :
       {"", "black", "#fff", "#12345", "#1234567", "#123456789", "#gg0000",
        "{player}", "{}", "{Player.video}", "{player..video}",
        "{player.video.}", "player.video.backdrop", "{player.video.backdrop"}) {
    EXPECT_TRUE(absl::IsInvalidArgument(
        store_.Set(Layer::kIntegrator, kUiVideoFillColor, invalid)))
        << invalid;
  }
  EXPECT_EQ(store_.Get(kUiVideoFillColor), "#11223344");
}

TEST_F(StoreTest, AnActiveThemeDecidesTheFillColour) {
  const auto theme = ThemeWithRequired(
      {Store::ThemeSetting{"ui.video.fill.mode", std::string("solid")},
       Store::ThemeSetting{"ui.video.fill.color", std::string("#102030")}});
  ASSERT_TRUE(store_.ReplaceTheme(theme).ok());
  EXPECT_EQ(store_.Get(kUiVideoFillColor), "#102030");
  ASSERT_TRUE(store_.Set(Layer::kUser, kUiVideoFillColor, "#abcdef").ok());
  EXPECT_EQ(store_.Get(kUiVideoFillColor), "#102030");
  store_.ClearTheme();
  EXPECT_EQ(store_.Get(kUiVideoFillColor), "#abcdef");
}

TEST_F(StoreTest, RejectsNonThemeableSettingsWithoutChangingActiveTheme) {
  using Setting = Store::ThemeSetting;
  const auto active =
      ThemeWithRequired({Setting{"ui.layout.desktop", std::string("active")}});
  ASSERT_TRUE(store_.ReplaceTheme(active).ok());
  const auto invalid = ThemeWithRequired(
      {Setting{"ui.layout.desktop", std::string("new")},
       Setting{"network.retry.max_attempts", std::int64_t{9}}});

  const absl::Status result = store_.ReplaceTheme(invalid);
  EXPECT_TRUE(absl::IsInvalidArgument(result));
  EXPECT_NE(result.message().find("network.retry.max_attempts"),
            std::string_view::npos);
  EXPECT_EQ(store_.Get(kUiLayoutDesktop), "active");
  EXPECT_EQ(store_.Get(kNetworkRetryMaxAttempts), 3);
}

TEST_F(StoreTest, ReplacingThemeDropsOmittedOptionalValues) {
  using Setting = Store::ThemeSetting;
  ASSERT_TRUE(store_.Set(Layer::kPortDefault, kUiLayoutDesktop, "port").ok());
  const auto initial = ThemeWithRequired(
      {Setting{"ui.layout.desktop", std::string("desktop-theme")}});
  const auto replacement = ThemeWithRequired(
      {Setting{"ui.layout.mobile", std::string("mobile-theme")}});
  ASSERT_TRUE(store_.ReplaceTheme(initial).ok());
  ASSERT_TRUE(store_.ReplaceTheme(replacement).ok());
  const Snapshot snapshot = store_.TakeSnapshot();
  EXPECT_EQ(snapshot.Get(kUiLayoutDesktop), "port");
  EXPECT_EQ(snapshot.Get(kUiLayoutMobile), "mobile-theme");
}

TEST_F(StoreTest, AnAttachedThemeDecidesTheSettingsItOwns) {
  constexpr std::array kLayers{Layer::kIntegrator, Layer::kUser,
                               Layer::kSource};
  const auto theme = ThemeWithRequired(
      {Store::ThemeSetting{"ui.progress.knob", std::string("awake")}});
  for (const Layer layer : kLayers) {
    ASSERT_TRUE(store_.SetFromString(layer, "ui.progress.knob", "never").ok());
    ASSERT_TRUE(
        store_.SetFromString(layer, "ui.controls.idle", "progress").ok());
    ASSERT_TRUE(store_.ReplaceTheme(theme).ok());
    const Snapshot snapshot = store_.TakeSnapshot();
    EXPECT_EQ(snapshot.Get(kUiProgressKnob), UiProgressKnob::kAwake);
    EXPECT_EQ(snapshot.Get(kUiControlsIdle), UiControlsIdle::kHidden);
    EXPECT_FALSE(snapshot.IsOverridden(kUiProgressKnob.Index()));
    EXPECT_FALSE(snapshot.IsOverridden(kUiControlsIdle.Index()));

    ASSERT_TRUE(store_.SetFromString(layer, "ui.progress.knob", "always").ok());
    EXPECT_EQ(store_.Get(kUiProgressKnob), UiProgressKnob::kAwake);

    store_.ClearTheme();
    EXPECT_EQ(store_.Get(kUiProgressKnob), UiProgressKnob::kAlways);
    EXPECT_EQ(store_.Get(kUiControlsIdle), UiControlsIdle::kProgress);
    store_.Reset(layer);
  }
}

TEST_F(StoreTest, AThemeThatArrivesTellsObserversOfTheSettingsItOwns) {
  TestTaskEnvironment environment;
  auto runner = environment.CreateSequencedTaskRunner(TaskPriority::kControl);
  std::vector<UiControlsIdle> seen;
  ASSERT_TRUE(
      store_.SetFromString(Layer::kUser, "ui.controls.idle", "progress").ok());
  auto subscription = store_.Observe<UiControlsIdle>(
      kUiControlsIdle, runner,
      [&seen](const UiControlsIdle& value) { seen.push_back(value); });
  ASSERT_TRUE(subscription.ok());
  ASSERT_TRUE(store_.ReplaceTheme(ThemeWithRequired({})).ok());
  environment.RunUntilIdle();
  store_.ClearTheme();
  environment.RunUntilIdle();
  EXPECT_EQ(seen, (std::vector<UiControlsIdle>{UiControlsIdle::kHidden,
                                               UiControlsIdle::kProgress}));
}

TEST_F(StoreTest, OnlyThemeableSettingsAreOwnedByTheTheme) {
  for (const SettingInfo& info : GetRegistry().settings) {
    if (info.theme_owned) {
      EXPECT_NE(info.themeable, Themeable::kNo) << info.name;
    }
  }
}

TEST_F(StoreTest, ThemeChangesNotifyOnlyWhenTheEffectiveValueChanges) {
  using Setting = Store::ThemeSetting;
  TestTaskEnvironment environment;
  auto runner = environment.CreateSequencedTaskRunner(TaskPriority::kControl);
  std::vector<std::string> seen;
  auto subscription = store_.Observe<std::string>(
      kUiLayoutDesktop, runner,
      [&seen](const std::string& value) { seen.push_back(value); });
  ASSERT_TRUE(subscription.ok());
  const auto theme =
      ThemeWithRequired({Setting{"ui.layout.desktop", std::string("theme")}});
  ASSERT_TRUE(store_.ReplaceTheme(theme).ok());
  ASSERT_TRUE(store_.Set(Layer::kUser, kUiLayoutDesktop, "user").ok());
  const auto shadowed = ThemeWithRequired(
      {Setting{"ui.layout.desktop", std::string("next-theme")}});
  const auto repeated = ThemeWithRequired({shadowed.front(), shadowed.front()});
  ASSERT_TRUE(store_.ReplaceTheme(shadowed).ok());
  EXPECT_TRUE(absl::IsInvalidArgument(store_.ReplaceTheme(repeated)));
  store_.Reset(Layer::kUser, kUiLayoutDesktop);
  store_.ClearTheme();

  EXPECT_TRUE(seen.empty());
  environment.RunUntilIdle();
  EXPECT_EQ(seen,
            (std::vector<std::string>{"theme", "user", "next-theme", ""}));
}

TEST(StoreThemeTest, ReportsMissingRequiredValueEvenWithAnIntegratorValue) {
  SettingInfo required = GetRegistry().settings[kUiLayoutDesktop.Index()];
  required.themeable = Themeable::kRequired;
  const std::array settings{required};
  const Registry registry{.settings = settings, .aliases = {}};
  Store store(registry, Platform::kLinux);
  constexpr Key<std::string> key(0);
  ASSERT_TRUE(store.Set(Layer::kIntegrator, key, "app").ok());

  const absl::Status missing = store.ReplaceTheme({});
  EXPECT_TRUE(absl::IsInvalidArgument(missing));
  EXPECT_NE(missing.message().find(required.name), std::string_view::npos);

  const std::array theme{
      Store::ThemeSetting{std::string(required.name), std::string("theme")}};
  ASSERT_TRUE(store.ReplaceTheme(theme).ok());
  EXPECT_EQ(store.Get(key), "app");
  store.Reset(Layer::kIntegrator, key);
  EXPECT_EQ(store.Get(key), "theme");
  EXPECT_TRUE(absl::IsInvalidArgument(store.ReplaceTheme({})));
  EXPECT_EQ(store.Get(key), "theme");
}

TEST(StoreThemeTest, ValidatesAspectRatioForThemeAndStringWrites) {
  SettingInfo ratio = GetRegistry().settings[kUiLayoutDesktop.Index()];
  ratio.string_format = "aspect_ratio";
  ratio.default_string = "1:1";
  const std::array settings{ratio};
  const Registry registry{.settings = settings, .aliases = {}};
  Store store(registry, Platform::kLinux);
  for (const std::string_view valid : {"16:9", "10000:1", "1:10000"}) {
    const std::array theme{
        Store::ThemeSetting{std::string(ratio.name), std::string(valid)}};
    EXPECT_TRUE(store.ReplaceTheme(theme).ok()) << valid;
    EXPECT_TRUE(store.SetFromString(Layer::kUser, ratio.name, valid).ok())
        << valid;
  }
  for (const std::string_view invalid :
       {"", "0:9", "16:9:1", "16/9", "10001:9", "01:9", "16:", "16: 9"}) {
    const std::array theme{
        Store::ThemeSetting{std::string(ratio.name), std::string(invalid)}};
    EXPECT_TRUE(absl::IsInvalidArgument(store.ReplaceTheme(theme))) << invalid;
    EXPECT_TRUE(absl::IsInvalidArgument(
        store.SetFromString(Layer::kUser, ratio.name, invalid)))
        << invalid;
  }
}

TEST(StoreThemeTest, OptionalAspectRatioCanClearABoundWithAnEmptyString) {
  SettingInfo ratio = GetRegistry().settings[kUiLayoutDesktop.Index()];
  ratio.string_format = "optional_aspect_ratio";
  const std::array settings{ratio};
  const Registry registry{.settings = settings, .aliases = {}};
  Store store(registry, Platform::kLinux);
  constexpr Key<std::string> key(0);
  const std::array theme{
      Store::ThemeSetting{std::string(ratio.name), std::string("16:9")}};
  ASSERT_TRUE(store.ReplaceTheme(theme).ok());
  EXPECT_EQ(store.Get(key), "16:9");
  ASSERT_TRUE(store.SetFromString(Layer::kUser, ratio.name, "").ok());
  EXPECT_TRUE(store.Get(key).empty());
  store.Reset(Layer::kUser, key);
  const std::array unbounded{
      Store::ThemeSetting{std::string(ratio.name), std::string()}};
  ASSERT_TRUE(store.ReplaceTheme(unbounded).ok());
  EXPECT_TRUE(store.Get(key).empty());
  EXPECT_TRUE(absl::IsInvalidArgument(
      store.SetFromString(Layer::kUser, ratio.name, "10001:9")));
}

TEST_F(StoreTest, OverriddenIndicesListSettingsSetAboveThePortDefaults) {
  EXPECT_TRUE(store_.OverriddenIndices().empty());
  ASSERT_TRUE(
      store_.Set(Layer::kPortDefault, kNetworkRetryMaxAttempts, 5).ok());
  EXPECT_TRUE(store_.OverriddenIndices().empty());
  ASSERT_TRUE(store_.Set(Layer::kUser, kNetworkRetryMaxAttempts, 6).ok());
  ASSERT_TRUE(store_.Set(Layer::kSource, kQoeSnapshotIntervalMs, 500).ok());
  EXPECT_EQ(store_.OverriddenIndices(),
            (std::vector<std::size_t>{kNetworkRetryMaxAttempts.Index(),
                                      kQoeSnapshotIntervalMs.Index()}));
  store_.SetUserLocked(kNetworkRetryMaxAttempts, true);
  EXPECT_EQ(store_.OverriddenIndices(),
            (std::vector<std::size_t>{kQoeSnapshotIntervalMs.Index()}));
  store_.Reset(Layer::kSource, kQoeSnapshotIntervalMs);
  EXPECT_TRUE(store_.OverriddenIndices().empty());
}

TEST_F(StoreTest, SnapshotsRecordWhichSettingsAreOverridden) {
  ASSERT_TRUE(
      store_.Set(Layer::kPortDefault, kNetworkRetryMaxAttempts, 5).ok());
  ASSERT_TRUE(store_.Set(Layer::kIntegrator, kEngineThreadsMaxWorkers, 2).ok());
  ASSERT_TRUE(store_.Set(Layer::kUser, kTextFontSizePercent, 120).ok());
  ASSERT_TRUE(store_.Set(Layer::kSource, kQoeSnapshotIntervalMs, 500).ok());
  const Snapshot snapshot = store_.TakeSnapshot();
  EXPECT_FALSE(snapshot.IsOverridden(kNetworkRetryMaxAttempts.Index()));
  EXPECT_TRUE(snapshot.IsOverridden(kQoeSnapshotIntervalMs.Index()));
  EXPECT_TRUE(snapshot.IsOverridden(kTextFontSizePercent.Index()));
  EXPECT_TRUE(snapshot.IsOverridden(kEngineThreadsMaxWorkers.Index()));
  EXPECT_FALSE(snapshot.IsOverridden(GetRegistry().settings.size()));

  store_.SetUserLocked(kTextFontSizePercent, true);
  EXPECT_FALSE(
      store_.TakeSnapshot().IsOverridden(kTextFontSizePercent.Index()));
  EXPECT_TRUE(snapshot.IsOverridden(kTextFontSizePercent.Index()));
  EXPECT_FALSE(Snapshot().IsOverridden(kQoeSnapshotIntervalMs.Index()));
}

TEST_F(StoreTest, HigherLayersWinRegardlessOfWriteOrder) {
  const Key<std::int64_t> key = kNetworkRetryMaxAttempts;
  ASSERT_TRUE(store_.Set(Layer::kSource, key, 8).ok());
  ASSERT_TRUE(store_.Set(Layer::kPortDefault, key, 5).ok());
  ASSERT_TRUE(store_.Set(Layer::kUser, key, 7).ok());
  EXPECT_EQ(store_.Get(key), 8);
}

TEST_F(StoreTest, ResetLayerClearsEveryKeyInThatLayerOnly) {
  ASSERT_TRUE(store_.Set(Layer::kUser, kNetworkRetryMaxAttempts, 9).ok());
  ASSERT_TRUE(store_
                  .Set(Layer::kUser, kObservabilityLogLevel,
                       ObservabilityLogLevel::kError)
                  .ok());
  ASSERT_TRUE(store_.Set(Layer::kIntegrator, kNetworkRetryMaxAttempts, 4).ok());
  store_.Reset(Layer::kUser);
  EXPECT_EQ(store_.Get(kNetworkRetryMaxAttempts), 4);
  EXPECT_EQ(store_.Get(kObservabilityLogLevel), ObservabilityLogLevel::kInfo);
}

TEST_F(StoreTest, ResetByNameClearsOnlyTheNamedLayerAndRejectsUnknownKeys) {
  ASSERT_TRUE(store_.Set(Layer::kIntegrator, kTextFontSizePercent, 150).ok());
  ASSERT_TRUE(store_.Set(Layer::kUser, kTextFontSizePercent, 100).ok());
  ASSERT_TRUE(store_.Set(Layer::kUser, kTextTextColour, "#112233").ok());
  ASSERT_TRUE(store_.Set(Layer::kSource, kTextFontSizePercent, 200).ok());
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Reset(Layer::kUser, "missing")));
  EXPECT_TRUE(store_.IsExplicitlySet(kTextFontSizePercent));
  ASSERT_TRUE(store_.Reset(Layer::kUser, "text.font_size_percent").ok());
  EXPECT_FALSE(store_.IsExplicitlySet(kTextFontSizePercent));
  EXPECT_TRUE(store_.IsExplicitlySet(kTextTextColour));
  EXPECT_EQ(store_.Get(kTextFontSizePercent), 200);
  store_.Reset(Layer::kSource, kTextFontSizePercent);
  EXPECT_EQ(store_.Get(kTextFontSizePercent), 150);
  EXPECT_TRUE(store_.Reset(Layer::kUser, "text.font_size_percent").ok());
}

TEST_F(StoreTest, InvalidSetReturnsInvalidArgumentAndLeavesTheStoreUnchanged) {
  ASSERT_TRUE(store_.Set(Layer::kUser, kNetworkRetryMaxAttempts, 5).ok());
  for (const std::int64_t invalid :
       {std::int64_t{-1}, std::int64_t{2147483648}}) {
    const absl::Status status =
        store_.Set(Layer::kUser, kNetworkRetryMaxAttempts, invalid);
    EXPECT_TRUE(absl::IsInvalidArgument(status)) << status;
    EXPECT_EQ(store_.Get(kNetworkRetryMaxAttempts), 5);
    const auto detail = base::GetErrorDetail(status);
    ASSERT_TRUE(detail.ok());
    ASSERT_TRUE(detail->has_value());
    EXPECT_EQ((*detail)->code, base::ErrorCode::kSettingsInvalid);
    EXPECT_EQ((*detail)->context.at("setting"), "network.retry.max_attempts");
  }
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(
      Layer::kUser, kEngineThreadsYieldBudgetMs, absl::Milliseconds(9))));
}

TEST_F(StoreTest, DurationsMustBeWholeMilliseconds) {
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.Set(Layer::kUser, kPlayerEventsTimeupdateIntervalMs,
                 absl::Microseconds(1500))));
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.Set(Layer::kUser, kPlayerEventsTimeupdateIntervalMs,
                 absl::InfiniteDuration())));
  EXPECT_EQ(store_.Get(kPlayerEventsTimeupdateIntervalMs),
            absl::Milliseconds(250));
  ASSERT_TRUE(store_
                  .Set(Layer::kUser, kPlayerEventsTimeupdateIntervalMs,
                       absl::Milliseconds(40))
                  .ok());
  EXPECT_EQ(store_.Get(kPlayerEventsTimeupdateIntervalMs),
            absl::Milliseconds(40));
}

TEST_F(StoreTest, StringKeysAndAssignmentsUseTheSameValidation) {
  ASSERT_TRUE(
      store_.SetFromAssignment(Layer::kUser, "network.retry.max_attempts=9")
          .ok());
  EXPECT_EQ(store_.Get(kNetworkRetryMaxAttempts), 9);
  ASSERT_TRUE(store_
                  .SetFromString(Layer::kUser, "observability.log.categories",
                                 "net,abr")
                  .ok());
  EXPECT_EQ(store_.Get(kObservabilityLogCategories),
            (std::vector<std::string>{"net", "abr"}));
  for (const char* invalid :
       {"network.retry.max_attempts=-3", "network.retry.max_attempts=abc",
        "network.retry.max_attempts", "=5", "unknown.key=1",
        "observability.log.level=loud", "observability.log.categories=net,,abr",
        "observability.log.categories=unknown"}) {
    EXPECT_TRUE(absl::IsInvalidArgument(
        store_.SetFromAssignment(Layer::kUser, invalid)))
        << invalid;
  }
  EXPECT_EQ(store_.Get(kNetworkRetryMaxAttempts), 9);
  EXPECT_EQ(store_.Get(kObservabilityLogLevel), ObservabilityLogLevel::kInfo);
}

TEST_F(StoreTest, IntegratorLockExcludesTheUserLayerIncludingOlderValues) {
  const Key<std::int64_t> key = kNetworkRetryMaxAttempts;
  ASSERT_TRUE(store_.Set(Layer::kUser, key, 7).ok());
  ASSERT_TRUE(store_.Set(Layer::kIntegrator, key, 6).ok());
  store_.SetUserLocked(key, true);
  EXPECT_EQ(store_.Get(key), 6);
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(Layer::kUser, key, 8)));
  EXPECT_EQ(store_.Get(key), 6);
  ASSERT_TRUE(store_.Set(Layer::kSource, key, 9).ok());
  EXPECT_EQ(store_.Get(key), 9);
  store_.SetUserLocked(key, false);
  store_.Reset(Layer::kSource, key);
  EXPECT_EQ(store_.Get(key), 7);
}

TEST_F(StoreTest, RestartKeysCannotBeOverriddenPerSource) {
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.Set(Layer::kSource, kEngineThreadsMaxWorkers, 4)));
  EXPECT_TRUE(store_.Set(Layer::kUser, kEngineThreadsMaxWorkers, 4).ok());
  EXPECT_TRUE(store_
                  .Set(Layer::kSource, kObservabilityLogLevel,
                       ObservabilityLogLevel::kDebug)
                  .ok());
}

TEST_F(StoreTest, LiveSettingsValidatePerSourceAndRestoreLowerLayers) {
  EXPECT_EQ(store_.Get(kLiveTargetLatencyMs), absl::Milliseconds(3500));
  EXPECT_EQ(store_.Get(kLiveMinLatencyMs), absl::Milliseconds(2000));
  EXPECT_EQ(store_.Get(kLiveMaxLatencyMs), absl::Milliseconds(10000));
  ASSERT_TRUE(
      store_.Set(Layer::kUser, kLiveTargetLatencyMs, absl::Milliseconds(4000))
          .ok());
  ASSERT_TRUE(
      store_.Set(Layer::kSource, kLiveTargetLatencyMs, absl::Milliseconds(2500))
          .ok());
  EXPECT_EQ(store_.Get(kLiveTargetLatencyMs), absl::Milliseconds(2500));
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(
      Layer::kSource, kLiveTargetLatencyMs, absl::Milliseconds(499))));
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(
      Layer::kSource, kLiveTargetLatencyMs, absl::Milliseconds(120001))));
  EXPECT_EQ(store_.Get(kLiveTargetLatencyMs), absl::Milliseconds(2500));
  ASSERT_TRUE(
      store_.Set(Layer::kSource, kLiveMinLatencyMs, absl::Milliseconds(1000))
          .ok());
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.Set(Layer::kSource, kLiveMinLatencyMs, absl::Milliseconds(499))));
  ASSERT_TRUE(
      store_.Set(Layer::kSource, kLiveMaxLatencyMs, absl::Milliseconds(15000))
          .ok());
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(
      Layer::kSource, kLiveMaxLatencyMs, absl::Milliseconds(120001))));

  ASSERT_TRUE(store_.Set(Layer::kUser, kLiveCatchupMinRatePercent, 95).ok());
  ASSERT_TRUE(store_.Set(Layer::kSource, kLiveCatchupMinRatePercent, 98).ok());
  EXPECT_EQ(store_.Get(kLiveCatchupMinRatePercent), 98);
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.Set(Layer::kSource, kLiveCatchupMinRatePercent, 49)));
  EXPECT_EQ(store_.Get(kLiveCatchupMinRatePercent), 98);
  ASSERT_TRUE(store_.Set(Layer::kSource, kLiveCatchupMaxRatePercent, 105).ok());
  ASSERT_TRUE(store_.Set(Layer::kSource, kLiveLowLatencyEnabled, false).ok());
  store_.Reset(Layer::kSource);
  EXPECT_EQ(store_.Get(kLiveTargetLatencyMs), absl::Milliseconds(4000));
  EXPECT_EQ(store_.Get(kLiveMinLatencyMs), absl::Milliseconds(2000));
  EXPECT_EQ(store_.Get(kLiveMaxLatencyMs), absl::Milliseconds(10000));
  EXPECT_EQ(store_.Get(kLiveCatchupMinRatePercent), 95);
  EXPECT_EQ(store_.Get(kLiveCatchupMaxRatePercent), 103);
  EXPECT_TRUE(store_.Get(kLiveLowLatencyEnabled));
}

TEST_F(StoreTest, ProtocolSettingsValidateAndRespectPlatformSupport) {
  EXPECT_EQ(store_.Get(kNetworkSrtLatencyMs), absl::Milliseconds(120));
  EXPECT_EQ(store_.Get(kNetworkProtocolJitterBufferMs),
            absl::Milliseconds(200));
  EXPECT_EQ(store_.Get(kNetworkSrtStreamid), "");
  EXPECT_EQ(store_.Get(kNetworkUdpReceiveBufferBytes), std::uint64_t{2097152});

  ASSERT_TRUE(
      store_.Set(Layer::kSource, kNetworkSrtLatencyMs, absl::Milliseconds(20))
          .ok());
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(
      Layer::kSource, kNetworkSrtLatencyMs, absl::Milliseconds(8001))));
  EXPECT_EQ(store_.Get(kNetworkSrtLatencyMs), absl::Milliseconds(20));

  ASSERT_TRUE(store_
                  .Set(Layer::kSource, kNetworkProtocolJitterBufferMs,
                       absl::Milliseconds(0))
                  .ok());
  EXPECT_EQ(store_.Get(kNetworkProtocolJitterBufferMs), absl::Milliseconds(0));
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(
      Layer::kSource, kNetworkProtocolJitterBufferMs, absl::Milliseconds(-1))));
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(Layer::kSource,
                                                 kNetworkProtocolJitterBufferMs,
                                                 absl::Milliseconds(5001))));
  EXPECT_EQ(store_.Get(kNetworkProtocolJitterBufferMs), absl::Milliseconds(0));

  ASSERT_TRUE(store_
                  .Set(Layer::kSource, kNetworkSrtStreamid,
                       std::string("read:live/stream"))
                  .ok());
  EXPECT_EQ(store_.Get(kNetworkSrtStreamid), "read:live/stream");

  ASSERT_TRUE(store_
                  .Set(Layer::kSource, kNetworkUdpReceiveBufferBytes,
                       std::uint64_t{65536})
                  .ok());
  EXPECT_EQ(store_.Get(kNetworkUdpReceiveBufferBytes), std::uint64_t{65536});
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(
      Layer::kSource, kNetworkUdpReceiveBufferBytes, std::uint64_t{65535})));
  EXPECT_TRUE(absl::IsInvalidArgument(store_.Set(
      Layer::kSource, kNetworkUdpReceiveBufferBytes, std::uint64_t{67108865})));
  EXPECT_EQ(store_.Get(kNetworkUdpReceiveBufferBytes), std::uint64_t{65536});

  ASSERT_TRUE(
      store_.SetFromString(Layer::kSource, "network.rtsp.transport", "udp")
          .ok());
  EXPECT_EQ(store_.Get(kNetworkRtspTransport), NetworkRtspTransport::kUdp);
  EXPECT_TRUE(absl::IsInvalidArgument(store_.SetFromString(
      Layer::kSource, "network.rtsp.transport", "udp_multicast")));
  ASSERT_TRUE(
      store_.SetFromString(Layer::kSource, "network.srt.pbkeylen", "32").ok());
  EXPECT_TRUE(absl::IsInvalidArgument(
      store_.SetFromString(Layer::kSource, "network.srt.pbkeylen", "17")));
  Store web(GetRegistry(), Platform::kWeb);
  EXPECT_FALSE(web.IsSupported(kNetworkSrtLatencyMs));
  EXPECT_FALSE(web.IsSupported(kNetworkProtocolJitterBufferMs));
  EXPECT_FALSE(web.IsSupported(kNetworkSrtStreamid));
  EXPECT_FALSE(web.IsSupported(kNetworkUdpReceiveBufferBytes));
  EXPECT_TRUE(web.IsSupported(kLiveTargetLatencyMs));
  EXPECT_TRUE(web.IsSupported(kLiveMinLatencyMs));
  EXPECT_TRUE(web.IsSupported(kLiveMaxLatencyMs));
  EXPECT_TRUE(web.IsSupported(kLiveCatchupMinRatePercent));
  EXPECT_TRUE(
      web.Set(Layer::kSource, kNetworkSrtStreamid, std::string("ignored"))
          .ok());
  EXPECT_EQ(web.Get(kNetworkSrtStreamid), "");
}

TEST_F(StoreTest, SrtStreamIdRejectsOversizedValuesWithoutExposingThem) {
  const std::string max_id(512, 'a');
  ASSERT_TRUE(store_.Set(Layer::kSource, kNetworkSrtStreamid, max_id).ok());
  std::string oversized_id = "private-identifier";
  oversized_id.resize(513, 'a');
  const auto status = store_.SetFromString(
      Layer::kSource, "network.srt.streamid", oversized_id);
  ASSERT_TRUE(absl::IsInvalidArgument(status));
  EXPECT_EQ(status.message().find("private-identifier"), std::string::npos);
  EXPECT_EQ(store_.Get(kNetworkSrtStreamid), max_id);
}

TEST_F(StoreTest, UnsupportedPlatformWritesAreAcceptedAndIgnored) {
  EXPECT_FALSE(store_.IsSupported(kEngineThreadsYieldBudgetMs));
  EXPECT_TRUE(store_.IsSupported(kNetworkRetryMaxAttempts));
  EXPECT_TRUE(
      store_
          .Set(Layer::kUser, kEngineThreadsYieldBudgetMs, absl::Milliseconds(4))
          .ok());
  EXPECT_EQ(store_.Get(kEngineThreadsYieldBudgetMs), absl::ZeroDuration());

  Store web(GetRegistry(), Platform::kWeb);
  EXPECT_TRUE(web.IsSupported(kEngineThreadsYieldBudgetMs));
  ASSERT_TRUE(
      web.Set(Layer::kUser, kEngineThreadsYieldBudgetMs, absl::Milliseconds(4))
          .ok());
  EXPECT_EQ(web.Get(kEngineThreadsYieldBudgetMs), absl::Milliseconds(4));
}

TEST_F(StoreTest, PlaybackPathIsValidatedAndAvailableOnApplePlatforms) {
  for (const Platform platform :
       {Platform::kMacos, Platform::kIos, Platform::kIpados, Platform::kTvos}) {
    Store apple(GetRegistry(), platform);
    EXPECT_TRUE(apple.IsSupported(kPlaybackPath));
    EXPECT_EQ(apple.Get(kPlaybackPath), PlaybackPath::kAuto);
    for (const auto& [text, expected] :
         {std::pair{"pipeline", PlaybackPath::kPipeline},
          std::pair{"avplayer", PlaybackPath::kAvplayer},
          std::pair{"auto", PlaybackPath::kAuto}}) {
      ASSERT_TRUE(
          apple.SetFromString(Layer::kSource, "playback.path", text).ok());
      EXPECT_EQ(apple.Get(kPlaybackPath), expected);
    }
    EXPECT_TRUE(absl::IsInvalidArgument(
        apple.SetFromString(Layer::kSource, "playback.path", "invalid")));
    EXPECT_EQ(apple.Get(kPlaybackPath), PlaybackPath::kAuto);
  }
  for (const Platform platform :
       {Platform::kLinux, Platform::kWindows, Platform::kAndroid,
        Platform::kGoogleTv, Platform::kWeb}) {
    Store other(GetRegistry(), platform);
    EXPECT_FALSE(other.IsSupported(kPlaybackPath));
    ASSERT_TRUE(
        other.SetFromString(Layer::kIntegrator, "playback.path", "pipeline")
            .ok());
    EXPECT_EQ(other.Get(kPlaybackPath), PlaybackPath::kAuto);
  }
}

TEST_F(StoreTest, WebPresentationSettingsValidateAndRespectPlatformSupport) {
  Store web(GetRegistry(), Platform::kWeb);
  EXPECT_TRUE(web.IsSupported(kEngineMseManagedMediaSource));
  EXPECT_EQ(web.Get(kEngineMseManagedMediaSource),
            EngineMseManagedMediaSource::kAuto);
  EXPECT_TRUE(web.IsSupported(kEngineMseAirplayAlternateSourceEnabled));
  EXPECT_TRUE(web.Get(kEngineMseAirplayAlternateSourceEnabled));
  EXPECT_FALSE(store_.IsSupported(kEngineMseAirplayAlternateSourceEnabled));
  EXPECT_TRUE(web.IsSupported(kUiFullscreenMode));
  EXPECT_EQ(web.Get(kUiFullscreenMode), UiFullscreenMode::kAuto);
  EXPECT_TRUE(web.IsSupported(kUiFullscreenLockOrientation));
  EXPECT_EQ(web.Get(kUiFullscreenLockOrientation),
            UiFullscreenLockOrientation::kContent);
  ASSERT_TRUE(web.SetFromAssignment(Layer::kIntegrator,
                                    "ui.fullscreen.lock_orientation=landscape")
                  .ok());
  EXPECT_EQ(web.Get(kUiFullscreenLockOrientation),
            UiFullscreenLockOrientation::kLandscape);
  EXPECT_TRUE(web.IsSupported(kUiFullscreenSwipeGesture));
  EXPECT_FALSE(web.Get(kUiFullscreenSwipeGesture));
  EXPECT_FALSE(store_.IsSupported(kUiFullscreenSwipeGesture));
  EXPECT_FALSE(store_.IsSupported(kUiFullscreenLockOrientation));
  EXPECT_TRUE(web.IsSupported(kUiPipEnabled));
  EXPECT_TRUE(web.Get(kUiPipEnabled));
  EXPECT_TRUE(web.IsSupported(kUiPipAutoEnter));
  EXPECT_TRUE(web.IsSupported(kUiPipMirrorCaptions));
  EXPECT_FALSE(store_.IsSupported(kEngineMseManagedMediaSource));
  EXPECT_FALSE(store_.IsSupported(kUiFullscreenMode));
  EXPECT_FALSE(web.Get(kUiPipAutoEnter));
  EXPECT_TRUE(web.Get(kUiPipMirrorCaptions));
  ASSERT_TRUE(web.SetFromAssignment(Layer::kIntegrator,
                                    "engine.mse.managed_media_source=always")
                  .ok());
  EXPECT_EQ(web.Get(kEngineMseManagedMediaSource),
            EngineMseManagedMediaSource::kAlways);
  EXPECT_TRUE(absl::IsInvalidArgument(web.SetFromAssignment(
      Layer::kIntegrator, "engine.mse.managed_media_source=invalid")));
  EXPECT_EQ(web.Get(kEngineMseManagedMediaSource),
            EngineMseManagedMediaSource::kAlways);
  ASSERT_TRUE(
      web.SetFromAssignment(Layer::kUser, "ui.pip.auto_enter=true").ok());
  EXPECT_TRUE(web.Get(kUiPipAutoEnter));
}

TEST_F(StoreTest, AutomaticZeroIsALiteralValueWithAnExplicitPolicy) {
  const SettingInfo& info =
      store_.Schema().settings[kEngineThreadsMaxWorkers.Index()];
  EXPECT_EQ(info.auto_policy, "hardware_concurrency_budget");
  EXPECT_EQ(
      store_.Schema().settings[kNetworkRetryMaxAttempts.Index()].auto_policy,
      "");
}

TEST_F(StoreTest, SnapshotsAreImmutableViews) {
  ASSERT_TRUE(store_.Set(Layer::kUser, kEngineThreadsMaxWorkers, 2).ok());
  const Snapshot before = store_.TakeSnapshot();
  ASSERT_TRUE(store_.Set(Layer::kUser, kEngineThreadsMaxWorkers, 6).ok());
  const Snapshot after = store_.TakeSnapshot();
  EXPECT_EQ(before.Get(kEngineThreadsMaxWorkers), 2);
  EXPECT_EQ(after.Get(kEngineThreadsMaxWorkers), 6);
  EXPECT_EQ(store_.Get(kEngineThreadsMaxWorkers), 6);
}

TEST_F(StoreTest, SnapshotsPreserveExplicitStyleState) {
  const Snapshot initial = store_.TakeSnapshot();
  EXPECT_FALSE(initial.IsExplicitlySet(kTextFontSizePercent));
  ASSERT_TRUE(
      store_.Set(Layer::kUser, kTextFontSizePercent, std::int64_t{120}).ok());
  const Snapshot updated = store_.TakeSnapshot();
  EXPECT_TRUE(updated.IsExplicitlySet(kTextFontSizePercent));
  EXPECT_EQ(updated.ResolveAuthorValue(kTextFontSizePercent, std::int64_t{135}),
            120);
  EXPECT_EQ(initial.ResolveAuthorValue(kTextFontSizePercent, std::int64_t{135}),
            135);
}

class ObserverTest : public StoreTest {
 protected:
  TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_ =
      environment_.CreateSequencedTaskRunner(TaskPriority::kControl);
  std::vector<ObservabilityLogLevel> seen_;

  absl::StatusOr<Subscription> Watch(
      const std::shared_ptr<base::SequencedTaskRunner>& runner) {
    return store_.Observe<ObservabilityLogLevel>(
        kObservabilityLogLevel, runner,
        [this, runner](const ObservabilityLogLevel& level) {
          EXPECT_TRUE(runner->RunsTasksInCurrentSequence());
          seen_.push_back(level);
        });
  }

  void SetLevel(Layer layer, ObservabilityLogLevel level) {
    ASSERT_TRUE(store_.Set(layer, kObservabilityLogLevel, level).ok());
  }
};

TEST_F(ObserverTest, NotificationsAreAsynchronousOnTheSubscribersRunner) {
  auto subscription = Watch(runner_);
  ASSERT_TRUE(subscription.ok());
  SetLevel(Layer::kUser, ObservabilityLogLevel::kDebug);
  EXPECT_TRUE(seen_.empty());
  environment_.RunUntilIdle();
  EXPECT_EQ(
      seen_,
      (std::vector<ObservabilityLogLevel>{ObservabilityLogLevel::kDebug}));
}

TEST_F(ObserverTest, FiresOncePerEffectiveChangeAndNeverForNoOpWrites) {
  auto subscription = Watch(runner_);
  ASSERT_TRUE(subscription.ok());
  SetLevel(Layer::kUser, ObservabilityLogLevel::kInfo);
  SetLevel(Layer::kUser, ObservabilityLogLevel::kDebug);
  SetLevel(Layer::kUser, ObservabilityLogLevel::kDebug);
  SetLevel(Layer::kIntegrator, ObservabilityLogLevel::kDebug);
  SetLevel(Layer::kPortDefault, ObservabilityLogLevel::kError);
  store_.Reset(Layer::kSource);
  EXPECT_FALSE(store_
                   .Set(Layer::kUser, kObservabilityLogLevel,
                        static_cast<ObservabilityLogLevel>(99))
                   .ok());
  environment_.RunUntilIdle();
  EXPECT_EQ(
      seen_,
      (std::vector<ObservabilityLogLevel>{ObservabilityLogLevel::kDebug}));

  store_.Reset(Layer::kUser);
  environment_.RunUntilIdle();
  EXPECT_EQ(seen_.size(), 1);
  store_.Reset(Layer::kIntegrator);
  environment_.RunUntilIdle();
  EXPECT_EQ(seen_,
            (std::vector<ObservabilityLogLevel>{
                ObservabilityLogLevel::kDebug, ObservabilityLogLevel::kError}));
}

TEST_F(ObserverTest, LockChangesNotifyWhenTheEffectiveValueChanges) {
  auto subscription = Watch(runner_);
  ASSERT_TRUE(subscription.ok());
  SetLevel(Layer::kUser, ObservabilityLogLevel::kDebug);
  environment_.RunUntilIdle();
  store_.SetUserLocked(kObservabilityLogLevel, true);
  store_.SetUserLocked(kObservabilityLogLevel, true);
  environment_.RunUntilIdle();
  store_.SetUserLocked(kObservabilityLogLevel, false);
  environment_.RunUntilIdle();
  EXPECT_EQ(seen_,
            (std::vector<ObservabilityLogLevel>{
                ObservabilityLogLevel::kDebug, ObservabilityLogLevel::kInfo,
                ObservabilityLogLevel::kDebug}));
}

TEST_F(ObserverTest, ExplicitObserversReceiveSameValueSetResetAndLockChanges) {
  std::vector<std::pair<std::int64_t, bool>> seen;
  std::vector<std::int64_t> ordinary;
  auto explicit_subscription = store_.ObserveWithExplicit<std::int64_t>(
      kTextFontSizePercent, runner_,
      [&](const std::int64_t& value, bool explicit_set) {
        EXPECT_TRUE(runner_->RunsTasksInCurrentSequence());
        seen.emplace_back(value, explicit_set);
      });
  auto ordinary_subscription = store_.Observe<std::int64_t>(
      kTextFontSizePercent, runner_,
      [&](const std::int64_t& value) { ordinary.push_back(value); });
  ASSERT_TRUE(explicit_subscription.ok());
  ASSERT_TRUE(ordinary_subscription.ok());

  ASSERT_TRUE(store_.Set(Layer::kUser, kTextFontSizePercent, 100).ok());
  ASSERT_TRUE(store_.Set(Layer::kUser, kTextFontSizePercent, 100).ok());
  store_.SetUserLocked(kTextFontSizePercent, true);
  store_.SetUserLocked(kTextFontSizePercent, true);
  store_.SetUserLocked(kTextFontSizePercent, false);
  ASSERT_TRUE(store_.Reset(Layer::kUser, "text.font_size_percent").ok());
  EXPECT_TRUE(seen.empty());
  environment_.RunUntilIdle();
  EXPECT_EQ(seen, (std::vector<std::pair<std::int64_t, bool>>{
                      {100, true}, {100, false}, {100, true}, {100, false}}));
  EXPECT_TRUE(ordinary.empty());
}

TEST_F(ObserverTest, ExplicitObserversCaptureValueAndStateOncePerChange) {
  std::vector<std::pair<std::int64_t, bool>> seen;
  auto subscription = store_.ObserveWithExplicit<std::int64_t>(
      kTextFontSizePercent, runner_,
      [&](const std::int64_t& value, bool explicit_set) {
        seen.emplace_back(value, explicit_set);
      });
  ASSERT_TRUE(subscription.ok());
  ASSERT_TRUE(store_.Set(Layer::kSource, kTextFontSizePercent, 150).ok());
  ASSERT_TRUE(store_.Set(Layer::kUser, kTextFontSizePercent, 120).ok());
  store_.Reset(Layer::kUser);
  store_.Reset(Layer::kSource);
  environment_.RunUntilIdle();
  EXPECT_EQ(seen, (std::vector<std::pair<std::int64_t, bool>>{
                      {150, false}, {150, true}, {150, false}, {100, false}}));
  ASSERT_TRUE(store_.Set(Layer::kUser, kTextFontSizePercent, 120).ok());
  subscription->Cancel();
  environment_.RunUntilIdle();
  EXPECT_EQ(seen.size(), 4);
}

TEST_F(ObserverTest, EachSubscriberIsDeliveredOnItsOwnRunnerAndCanCancel) {
  auto other_runner =
      environment_.CreateSequencedTaskRunner(TaskPriority::kBackground);
  auto first = Watch(runner_);
  ASSERT_TRUE(first.ok());
  std::vector<ObservabilityLogLevel> second_seen;
  auto second = store_.Observe<ObservabilityLogLevel>(
      kObservabilityLogLevel, other_runner,
      [&](const ObservabilityLogLevel& level) {
        EXPECT_TRUE(other_runner->RunsTasksInCurrentSequence());
        second_seen.push_back(level);
      });
  ASSERT_TRUE(second.ok());
  SetLevel(Layer::kUser, ObservabilityLogLevel::kWarning);
  first->Cancel();
  environment_.RunUntilIdle();
  EXPECT_TRUE(seen_.empty());
  EXPECT_EQ(
      second_seen,
      (std::vector<ObservabilityLogLevel>{ObservabilityLogLevel::kWarning}));
  SetLevel(Layer::kUser, ObservabilityLogLevel::kError);
  environment_.RunUntilIdle();
  EXPECT_TRUE(seen_.empty());
  EXPECT_EQ(second_seen.size(), 2);
}

TEST_F(ObserverTest, DestroyingTheSubscriptionStopsDelivery) {
  {
    auto subscription = Watch(runner_);
    ASSERT_TRUE(subscription.ok());
  }
  SetLevel(Layer::kUser, ObservabilityLogLevel::kDebug);
  environment_.RunUntilIdle();
  EXPECT_TRUE(seen_.empty());
}

TEST_F(ObserverTest, OnlyLiveKeysCanBeObserved) {
  const auto result = store_.Observe<std::int64_t>(
      kNetworkRetryMaxAttempts, runner_, [](const std::int64_t&) {});
  EXPECT_TRUE(absl::IsFailedPrecondition(result.status()));
}

TEST_F(ObserverTest, NotificationsOutliveTheStoreSafely) {
  std::vector<std::vector<std::string>> lists;
  absl::StatusOr<Subscription> subscription;
  {
    Store store(GetRegistry(), Platform::kLinux);
    subscription = store.Observe<std::vector<std::string>>(
        kObservabilityLogCategories, runner_,
        [&](const std::vector<std::string>& value) { lists.push_back(value); });
    ASSERT_TRUE(subscription.ok());
    ASSERT_TRUE(
        store.Set(Layer::kUser, kObservabilityLogCategories, {"net"}).ok());
  }
  environment_.RunUntilIdle();
  EXPECT_EQ(lists, (std::vector<std::vector<std::string>>{{"net"}}));
}

}
}
