#include "lux/desktop_ui/loading_ring.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "harness.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "scenarios.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/theme_files.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::CentrePlay;
using umbra::ui::ControlId;

constexpr std::array kLandscapeWidths = {200.0F, 239.0F, 240.0F, 339.0F,
                                         340.0F, 479.0F, 480.0F, 619.0F,
                                         620.0F, 960.0F};
constexpr std::array kUprightWindows = {Size{300, 540}, Size{360, 640},
                                        Size{600, 900}};
constexpr std::array kLocales = {Locale::kEnglish, Locale::kSpanish,
                                 Locale::kCatalan};
constexpr float kTolerance = 0.01F;
constexpr float kCaptionLine = 20;

std::vector<std::string> OfficialThemes() {
  std::vector<std::string> ids;
  for (const umbra::theme::EmbeddedTheme& entry :
       umbra::theme::EmbeddedThemes()) {
    ids.emplace_back(entry.id);
  }
  return ids;
}

std::string DesktopLayoutOf(std::string_view id) {
  for (const umbra::theme::EmbeddedTheme& entry :
       umbra::theme::EmbeddedThemes()) {
    if (entry.id != id) {
      continue;
    }
    const std::optional<umbra::theme::CompiledTheme> theme =
        umbra::theme::ReadCompiledTheme(entry.compiled, entry.shared);
    if (!theme.has_value()) {
      return {};
    }
    for (const umbra::theme::ThemeLayout& layout : theme->layouts.layouts) {
      if (layout.Serves("desktop")) {
        return layout.name;
      }
    }
  }
  return {};
}

using Scenario = std::function<void(umbra::ui::Harness&)>;

class LoadingRingTest : public ::testing::Test {
 protected:
  void SetUp() override {
    absl::StatusOr<std::unique_ptr<TextShaper>> shaper =
        TextShaper::Create(EmbeddedFontData());
    ASSERT_TRUE(shaper.ok()) << shaper.status();
    shaper_ = *std::move(shaper);
  }

  void Open(const std::string& id) {
    absl::StatusOr<DesktopTheme> theme = OpenDesktopTheme(
        ThemeRequest{.id = id, .options = {}, .layout = DesktopLayoutOf(id)});
    ASSERT_TRUE(theme.ok()) << theme.status();
    theme_ = *std::move(theme);
    std::vector<umbra::theme::Diagnostic> diagnostics;
    ASSERT_TRUE(theme_.feed->Select(umbra::theme::Palette::kSrgb,
                                    umbra::theme::Contexts{}, diagnostics));
    const absl::StatusOr<Style> style = StyleOf(*theme_.feed);
    ASSERT_TRUE(style.ok()) << style.status();
    style_ = *style;
    umbra::settings::Store settings(umbra::settings::GetRegistry(),
                                    umbra::settings::Platform::kLinux);
    ASSERT_TRUE(settings.ReplaceThemeJson(theme_.feed->Settings()).ok());
    const umbra::settings::Snapshot snapshot = settings.TakeSnapshot();
    centre_play_ =
        CentrePlayOf(snapshot.Get(umbra::settings::kUiControlsCentrePlay));
    glass_ = GlassOf(snapshot.Get(umbra::settings::kUiControlsGlass));
  }

  static umbra::ui::CentrePlay CentrePlayOf(
      umbra::settings::UiControlsCentrePlay value) {
    switch (value) {
      case umbra::settings::UiControlsCentrePlay::kNone:
        return umbra::ui::CentrePlay::kNone;
      case umbra::settings::UiControlsCentrePlay::kBare:
        return umbra::ui::CentrePlay::kBare;
      case umbra::settings::UiControlsCentrePlay::kDisc:
        return umbra::ui::CentrePlay::kDisc;
      case umbra::settings::UiControlsCentrePlay::kGlass:
        return umbra::ui::CentrePlay::kGlass;
    }
    return umbra::ui::CentrePlay::kNone;
  }

  static umbra::ui::ControlGlass GlassOf(
      umbra::settings::UiControlsGlass value) {
    switch (value) {
      case umbra::settings::UiControlsGlass::kFull:
        return umbra::ui::ControlGlass::kFull;
      case umbra::settings::UiControlsGlass::kInset:
        return umbra::ui::ControlGlass::kInset;
      case umbra::settings::UiControlsGlass::kAwake:
        return umbra::ui::ControlGlass::kAwake;
    }
    return umbra::ui::ControlGlass::kFull;
  }

  void Enter(const Scenario& scenario, Size window,
             Locale locale = Locale::kEnglish) {
    umbra::ui::UiConfig config;
    config.theme_layout = theme_.layout;
    config.centre_play = centre_play_;
    config.control_glass = glass_;
    config.viewport_controls = ViewportControlsFor(window, true);
    harness_ = std::make_unique<umbra::ui::Harness>(config);
    scenario(*harness_);
    catalogue_ = StringCatalogue(locale);
  }

  Layout Place(Size window) {
    snapshot_ = harness_->Snapshot();
    return ComputeLayout(LayoutInput{.viewport = window,
                                     .view_model = snapshot_.get(),
                                     .style = &style_,
                                     .shaper = shaper_.get(),
                                     .catalogue = &catalogue_});
  }

  DrawList Paint(const Layout& layout, ThemedChromeMotion* motion,
                 std::int64_t now_us) {
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout;
    input.style = &style_;
    input.shaper = shaper_.get();
    input.catalogue = &catalogue_;
    input.chrome_alpha = 1.0F;
    input.chrome_motion = motion;
    input.now_us = now_us;
    input.viewport = layout.viewport;
    return Compose(input);
  }

  struct Triangle {
    Point centre;
    float area = 0;
  };

  [[nodiscard]] std::optional<Triangle> TriangleIn(const Layout& layout) const {
    if (layout.centre_play.has_value()) {
      return Triangle{.centre = layout.centre_play->icon.Centre(),
                      .area = layout.centre_play->icon.width};
    }
    if (layout.viewport_controls == umbra::ui::ViewportControls::kMinimal) {
      if (const ControlLayout* play = layout.Find(ControlId::kPlayPause)) {
        const bool disc = DiscCentrePlay(snapshot_->layout.centre_play);
        return Triangle{.centre = play->icon.Centre(),
                        .area = disc ? kMinimalDiscIcon : play->icon.width};
      }
    }
    return std::nullopt;
  }

  DesktopTheme theme_;
  Style style_;
  umbra::ui::CentrePlay centre_play_ = umbra::ui::CentrePlay::kNone;
  umbra::ui::ControlGlass glass_ = umbra::ui::ControlGlass::kFull;
  std::unique_ptr<TextShaper> shaper_;
  StringCatalogue catalogue_{Locale::kEnglish};
  std::unique_ptr<umbra::ui::Harness> harness_;
  std::shared_ptr<const umbra::ui::ViewModel> snapshot_;
};

TEST(LoadingRingPlacementTest, FollowsTheApprovedTable) {
  struct Row {
    float width;
    bool edge;
    float area;
    float height;
    float line;
    float centre;
  };
  for (const Row& row : std::to_array<Row>({
           {.width = 960,
            .edge = false,
            .area = 72,
            .height = 49,
            .line = 7.2F,
            .centre = 0.5F},
           {.width = 960,
            .edge = true,
            .area = 60,
            .height = 41,
            .line = 6,
            .centre = 0.5F},
           {.width = 500,
            .edge = false,
            .area = 54,
            .height = 37,
            .line = 5.4F,
            .centre = 0.5F},
           {.width = 400,
            .edge = false,
            .area = 52,
            .height = 36,
            .line = 5.2F,
            .centre = 0.41F},
           {.width = 300,
            .edge = false,
            .area = 42,
            .height = 29,
            .line = 4.2F,
            .centre = 0.37F},
           {.width = 200,
            .edge = false,
            .area = 36,
            .height = 25,
            .line = 3.6F,
            .centre = 0.46F},
       })) {
    SCOPED_TRACE(row.width);
    const RingPlacement ring =
        PlaceLoadingRing(RingConditions{.viewport = Size{row.width, 1000},
                                        .kind = CentrePlay::kBare,
                                        .edge = row.edge});
    EXPECT_FLOAT_EQ(ring.area, row.area);
    EXPECT_NEAR(ring.height, row.height, 0.5F);
    EXPECT_NEAR(ring.line, row.line, kTolerance);
    EXPECT_NEAR(ring.centre.y, 1000 * row.centre, kTolerance);
    EXPECT_FLOAT_EQ(ring.centre.x, row.width / 2);
    EXPECT_FLOAT_EQ(ring.disc, 0);
  }
  for (const auto& [width, area, box] :
       std::to_array<std::array<float, 3>>({{960, 36, 72},
                                            {500, 30, 56},
                                            {400, 28, 56},
                                            {300, 28, 0},
                                            {200, 28, 40}})) {
    SCOPED_TRACE(width);
    for (const CentrePlay kind : {CentrePlay::kDisc, CentrePlay::kGlass}) {
      const RingPlacement ring = PlaceLoadingRing(
          RingConditions{.viewport = Size{width, 1000}, .kind = kind});
      EXPECT_FLOAT_EQ(ring.area, area);
      EXPECT_FLOAT_EQ(ring.disc, box);
    }
  }
  const RingPlacement upright = PlaceLoadingRing(RingConditions{
      .viewport = Size{330, 600}, .kind = CentrePlay::kBare, .upright = true});
  EXPECT_FLOAT_EQ(upright.area, 72);
  const RingPlacement tv = PlaceLoadingRing(RingConditions{
      .viewport = Size{1920, 1080}, .kind = CentrePlay::kGlass, .tv = true});
  EXPECT_FLOAT_EQ(tv.area, 54);
  EXPECT_FLOAT_EQ(tv.disc, 108);
}

TEST(LoadingRingPlacementTest, RisesBetween240And340WhereTheBarIsTall) {
  EXPECT_TRUE(TallRingBar(true, 2, false));
  EXPECT_FALSE(TallRingBar(true, 1, false));
  EXPECT_TRUE(TallRingBar(true, 1, true));
  EXPECT_TRUE(TallRingBar(false, 3, true));
  EXPECT_FALSE(TallRingBar(false, 3, false));
  EXPECT_FALSE(TallRingBar(false, 2, true));
  const auto centre = [](float width, bool tall) {
    return PlaceLoadingRing(RingConditions{.viewport = Size{width, 100},
                                           .kind = CentrePlay::kBare,
                                           .tall_bar = tall})
        .centre.y;
  };
  EXPECT_NEAR(centre(300, true), 28, kTolerance);
  EXPECT_NEAR(centre(300, false), 37, kTolerance);
  EXPECT_NEAR(centre(400, true), 41, kTolerance);
  EXPECT_NEAR(centre(200, true), 46, kTolerance);
}

TEST(LoadingRingPlacementTest, TurnsOnceInThreeSecondsWithReducedMotion) {
  EXPECT_FLOAT_EQ(ReducedRingTurnDegrees(0), 0);
  EXPECT_NEAR(ReducedRingTurnDegrees(750'000), 90, kTolerance);
  EXPECT_NEAR(ReducedRingTurnDegrees(1'500'000), 180, kTolerance);
  EXPECT_NEAR(ReducedRingTurnDegrees(kReducedRingTurnUs), 0, kTolerance);
}

TEST_F(LoadingRingTest, SeventeenOfficialThemesAreEmbedded) {
  EXPECT_EQ(OfficialThemes().size(), 17U);
}

TEST_F(LoadingRingTest, TheRingTakesTheCentreAndHeightOfTheTriangle) {
  for (const std::string& id : OfficialThemes()) {
    Open(id);
    std::vector<Size> windows;
    windows.reserve(kLandscapeWidths.size() + kUprightWindows.size());
    windows.reserve(kLandscapeWidths.size() + kUprightWindows.size());
    for (const float width : kLandscapeWidths) {
      windows.emplace_back(width, std::round(width * 9 / 16));
    }
    windows.insert(windows.end(), kUprightWindows.begin(),
                   kUprightWindows.end());
    for (const Size window : windows) {
      SCOPED_TRACE(absl::StrCat(id, " ", window.width, "x", window.height));
      Enter(testing::Paused<umbra::ui::Harness>, window);
      const Layout paused = Place(window);
      const std::optional<Triangle> play = TriangleIn(paused);
      Enter(testing::Buffering<umbra::ui::Harness>, window);
      const Layout waiting = Place(window);
      ASSERT_TRUE(waiting.spinner.has_value());
      const SpinnerLayout& ring = *waiting.spinner;
      EXPECT_TRUE(ring.ring);
      const float ring_height =
          ring.side * 2 * (kRingRadius + (kRingLine / 2)) / kRingDrawing;
      EXPECT_NEAR(ring.ring_height, ring_height, kTolerance);
      if (!play.has_value()) {
        EXPECT_GE(window.width, kMinimalPlayerWidth);
        EXPECT_LT(window.width, kNarrowPlayerWidth);
        EXPECT_NEAR(ring.centre.x, window.width / 2, kTolerance);
        continue;
      }
      EXPECT_NEAR(ring.centre.x, play->centre.x, kTolerance);
      EXPECT_NEAR(ring.centre.y, play->centre.y, kTolerance);
      EXPECT_NEAR(ring.side, play->area, kTolerance);
    }
  }
}

TEST_F(LoadingRingTest, UnderTheMinimalWidthTheTriangleFitsItsBoxAndIsCentred) {
  for (const std::string& id : OfficialThemes()) {
    Open(id);
    const Size window{200, 112};
    SCOPED_TRACE(id);
    Enter(testing::Paused<umbra::ui::Harness>, window);
    const Layout paused = Place(window);
    const ControlLayout* play = paused.Find(ControlId::kPlayPause);
    ASSERT_NE(play, nullptr);
    const Rect box{play->hit.Centre().x - (kMinimalPlaySize / 2.0F),
                   play->hit.Centre().y - (kMinimalPlaySize / 2.0F),
                   kMinimalPlaySize, kMinimalPlaySize};
    EXPECT_LE(play->icon.width, box.width);
    EXPECT_LE(play->icon.height, box.height);
    EXPECT_NEAR(play->icon.Centre().x, box.Centre().x, kTolerance);
    EXPECT_NEAR(play->icon.Centre().y, box.Centre().y, kTolerance);
  }
}

TEST_F(LoadingRingTest, TheDiscStaysStillWhilePlayTurnsIntoLoading) {
  for (const std::string& id : OfficialThemes()) {
    Open(id);
    const Size window{960, 540};
    Enter(testing::Paused<umbra::ui::Harness>, window);
    Layout layout = Place(window);
    if (!layout.centre_play.has_value() ||
        !DiscCentrePlay(layout.centre_play->kind)) {
      continue;
    }
    SCOPED_TRACE(id);
    const Rect disc = layout.centre_play->box;
    ThemedChromeMotion motion;
    const auto disc_fill = [&disc](const DrawList& list) {
      std::optional<RoundedRectCommand> found;
      for (const DrawCommand& command : list.Commands()) {
        if (const auto* box = std::get_if<RoundedRectCommand>(&command);
            box != nullptr && box->rect == disc && box->fill.alpha > 0) {
          found = *box;
        }
      }
      return found;
    };
    const std::int64_t now = 1'000'000;
    const std::optional<RoundedRectCommand> before =
        disc_fill(Paint(layout, &motion, now));
    ASSERT_TRUE(before.has_value());
    harness_->Send(umbra::ui::TogglePlay{});
    harness_->Send(umbra::ui::Waiting{});
    harness_->AdvanceMillis(600);
    layout = Place(window);
    ASSERT_TRUE(layout.centre_play.has_value());
    EXPECT_TRUE(layout.centre_play->loading);
    for (const std::int64_t step :
         {0, 40'000, 80'000, 120'000, 160'000, 400'000}) {
      SCOPED_TRACE(step);
      const std::optional<RoundedRectCommand> during =
          disc_fill(Paint(layout, &motion, now + step));
      ASSERT_TRUE(during.has_value());
      EXPECT_EQ(during->rect, before->rect);
      EXPECT_EQ(during->fill, before->fill);
      EXPECT_FLOAT_EQ(during->radius, before->radius);
    }
  }
}

TEST_F(LoadingRingTest, ReconnectingStandsBelowTheRingWhichDoesNotMove) {
  for (const std::string& id : OfficialThemes()) {
    Open(id);
    for (const float width : kLandscapeWidths) {
      const Size window{width, std::round(width * 9 / 16)};
      for (const Locale locale : kLocales) {
        SCOPED_TRACE(
            absl::StrCat(id, " ", width, " ", static_cast<int>(locale)));
        Enter(testing::Buffering<umbra::ui::Harness>, window, locale);
        const Layout waiting = Place(window);
        Enter(testing::Reconnecting<umbra::ui::Harness>, window, locale);
        const Layout reconnecting = Place(window);
        ASSERT_TRUE(waiting.spinner.has_value());
        ASSERT_TRUE(reconnecting.spinner.has_value());
        EXPECT_EQ(reconnecting.spinner->centre, waiting.spinner->centre);
        ASSERT_TRUE(reconnecting.reconnecting.has_value());
        const Rect& text = reconnecting.reconnecting->bounds;
        EXPECT_GE(text.y, reconnecting.spinner->centre.y +
                              (reconnecting.spinner->ring_height / 2));
        EXPECT_GE(text.y, reconnecting.spinner->centre.y +
                              (reconnecting.spinner->disc / 2));
        EXPECT_LE(text.Bottom(), window.height);
        if (reconnecting.captions.has_value() &&
            reconnecting.viewport_controls !=
                umbra::ui::ViewportControls::kMinimal) {
          const float line = reconnecting.captions->text.value_or(kCaptionLine);
          EXPECT_LE(text.Bottom(),
                    window.height - reconnecting.captions->shown - line);
        }
      }
    }
  }
}

TEST_F(LoadingRingTest, CompactGlassReconnectAttemptSharesTheStatusBaseline) {
  Open("cat.lux.theme.lantern");
  for (const Locale locale :
       {Locale::kEnglish, Locale::kSpanish, Locale::kCatalan, Locale::kRussian,
        Locale::kPseudoMirrored}) {
    for (const float width : {339.0F, 340.0F, 479.0F, 480.0F, 619.0F, 620.0F}) {
      SCOPED_TRACE(absl::StrCat(width, " ", static_cast<int>(locale)));
      const Size window{width, std::round(width * 9 / 16)};
      Enter(testing::Reconnecting<umbra::ui::Harness>, window, locale);
      const Layout layout = Place(window);
      ASSERT_TRUE(layout.reconnecting.has_value());
      const ReconnectLayout& status = *layout.reconnecting;
      ASSERT_EQ(status.text.size(), 1U);
      if (width == 339) {
        EXPECT_TRUE(status.detail.empty());
        continue;
      }
      ASSERT_EQ(status.detail.size(), 1U);
      const TextBlock& title = status.text.front();
      const TextBlock& detail = status.detail.front();
      EXPECT_FLOAT_EQ(detail.font_size, 12);
      if (width == 620) {
        EXPECT_GT(detail.origin.y, title.origin.y);
        continue;
      }
      EXPECT_FLOAT_EQ(detail.origin.y, title.origin.y);
      const float title_right =
          title.origin.x + (title.shaped.advance * title.font_size);
      const float detail_right =
          detail.origin.x + (detail.shaped.advance * detail.font_size);
      const bool mirrored = locale == Locale::kPseudoMirrored;
      const float gap = mirrored ? title.origin.x - detail_right
                                 : detail.origin.x - title_right;
      EXPECT_NEAR(gap, 7, kTolerance);
      const float left = std::min(title.origin.x, detail.origin.x);
      const float right = std::max(title_right, detail_right);
      EXPECT_NEAR((left + right) / 2, width / 2, kTolerance);
    }
  }
}

TEST_F(LoadingRingTest, ReconnectAttemptStaysBelowStatusInOtherLayouts) {
  for (const auto& [id, window] :
       {std::pair{"cat.lux.theme.lantern", Size{390, 693}},
        std::pair{"cat.lux.theme.beam", Size{600, 338}}}) {
    SCOPED_TRACE(id);
    Open(id);
    Enter(testing::Reconnecting<umbra::ui::Harness>, window);
    const Layout layout = Place(window);
    ASSERT_TRUE(layout.reconnecting.has_value());
    const ReconnectLayout& status = *layout.reconnecting;
    ASSERT_EQ(status.text.size(), 1U);
    ASSERT_EQ(status.detail.size(), 1U);
    EXPECT_GT(status.detail.front().origin.y, status.text.front().origin.y);
  }
}

TEST_F(LoadingRingTest, CaptionsReconnectingAndTheRingNeverTouch) {
  const auto ring_bottom = [](const SpinnerLayout& ring) {
    return ring.centre.y + (std::max(ring.ring_height, ring.disc) / 2);
  };
  for (const std::string& id : OfficialThemes()) {
    Open(id);
    std::vector<Size> windows;
    for (const float width : kLandscapeWidths) {
      windows.emplace_back(width, std::round(width * 9 / 16));
    }
    windows.insert(windows.end(), kUprightWindows.begin(),
                   kUprightWindows.end());
    for (const Size window : windows) {
      for (const Locale locale : kLocales) {
        SCOPED_TRACE(absl::StrCat(id, " ", window.width, "x", window.height,
                                  " ", static_cast<int>(locale)));
        Enter(testing::Buffering<umbra::ui::Harness>, window, locale);
        const Layout waiting = Place(window);
        Enter(testing::Reconnecting<umbra::ui::Harness>, window, locale);
        const Layout reconnecting = Place(window);
        ASSERT_TRUE(waiting.spinner.has_value());
        ASSERT_TRUE(reconnecting.spinner.has_value());
        ASSERT_TRUE(reconnecting.reconnecting.has_value());
        const Rect& text = reconnecting.reconnecting->bounds;
        EXPECT_GE(text.y, ring_bottom(*reconnecting.spinner));
        for (const Layout* layout : {&waiting, &reconnecting}) {
          if (!layout->captions.has_value()) {
            continue;
          }
          const float line = layout->captions->text.value_or(kCaptionLine);
          const float captions_top =
              window.height -
              std::max(layout->captions->shown, layout->captions->hidden) -
              line;
          EXPECT_LE(ring_bottom(*layout->spinner), captions_top);
          if (layout == &reconnecting) {
            EXPECT_LE(text.Bottom(), captions_top);
          }
        }
      }
    }
  }
}

TEST_F(LoadingRingTest, UnderTheMinimalWidthLiveIsHiddenWhileReconnecting) {
  const auto live = [](bool reconnecting) {
    return [reconnecting](umbra::ui::Harness& harness) {
      harness.Prepare(true);
      harness.Send(umbra::ui::DurationChanged{.duration_us = 0, .live = true});
      harness.Send(
          umbra::ui::SeekableChanged{.start_us = 0, .end_us = 29'999'999});
      if (reconnecting) {
        harness.Send(umbra::ui::ConnectionChanged{
            .loss =
                umbra::ui::ConnectionLoss{.attempt = 2, .attempt_limit = 3}});
      }
      harness.Send(umbra::ui::Waiting{});
      harness.AdvanceMillis(1000);
    };
  };
  for (const std::string& id : OfficialThemes()) {
    Open(id);
    for (const float width : {200.0F, 239.0F, 240.0F, 480.0F}) {
      const Size window{width, std::round(width * 9 / 16)};
      SCOPED_TRACE(absl::StrCat(id, " ", width));
      Enter(live(false), window);
      const bool shown = Place(window).Find(ControlId::kLive) != nullptr;
      Enter(live(true), window);
      const Layout reconnecting = Place(window);
      ASSERT_TRUE(reconnecting.reconnecting.has_value());
      if (width < kMinimalPlayerWidth) {
        EXPECT_EQ(reconnecting.Find(ControlId::kLive), nullptr);
      } else {
        EXPECT_EQ(reconnecting.Find(ControlId::kLive) != nullptr, shown);
      }
    }
  }
}

TEST_F(LoadingRingTest, TheWaitBeforeTheRingAppearsDoesNotChange) {
  for (const std::string& id :
       {std::string("cat.lux.theme.dawn"), std::string("cat.lux.theme.opal")}) {
    Open(id);
    SCOPED_TRACE(id);
    const Size window{960, 540};
    Enter(testing::Start<umbra::ui::Harness>, window);
    harness_->Send(umbra::ui::Waiting{});
    harness_->AdvanceMillis(499);
    EXPECT_FALSE(Place(window).spinner.has_value());
    harness_->AdvanceMillis(1);
    EXPECT_TRUE(Place(window).spinner.has_value());
  }
}

}
}
