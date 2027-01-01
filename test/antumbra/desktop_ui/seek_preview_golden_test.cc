#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_touch.h>
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "driver_harness.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "player_fixture.h"
#include "ui_rig.h"
#include "umbra/player/settings_access.h"
#include "umbra/player_ui/player_ui_adapter.h"
#include "umbra/theme/theme_files.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using penumbra::desktop::RgbaImage;
using testing::Rig;
using testing::RigOptions;
using testing::UiGpuTest;

constexpr double kThemePixelLimit = 48;
constexpr std::int64_t kDurationUs = 600'000'000;
constexpr std::int64_t kPositionUs = 228'000'000;
constexpr std::int64_t kBufferedUs = 330'000'000;
constexpr std::int64_t kSettleMillis = 250;
constexpr std::array<std::string_view, 17> kOfficialThemes = {
    "aurora",  "beam",     "comet", "dawn",     "daylight", "eclipse",
    "firefly", "glimmer",  "haze",  "horizon",  "lantern",  "laser",
    "lumen",   "meridian", "opal",  "spectrum", "twilight"};

class PreviewSettingsPlayer final : public umbra::player::test::PlayerFixture {
 public:
  umbra::ui::UiConfig Config(std::string_view theme_settings) {
    umbra::ui::UiConfig config;
    Create();
    EXPECT_NE(player_, nullptr);
    if (player_ == nullptr) {
      return config;
    }
    Do([&] {
      EXPECT_TRUE(umbra::player::internal::SettingsAccess::ReplaceTheme(
                      player_->settings(), theme_settings)
                      .ok());
      config = umbra::player_ui::UiConfigFromSettings(
          *player_, umbra::ui::Layout::kDesktop, false);
      umbra::player_ui::ApplyThemeClock(config, theme_settings, 1);
    });
    Destroy();
    return config;
  }

 private:
  void TestBody() override {}
};

std::int64_t At(double fraction) {
  return static_cast<std::int64_t>(static_cast<double>(kDurationUs) * fraction);
}

std::vector<umbra::ui::Chapter> Chapters() {
  return {{.start_us = 0, .end_us = At(0.2), .title = "Arrival"},
          {.start_us = At(0.2), .end_us = At(0.5), .title = "The valley"},
          {.start_us = At(0.5),
           .end_us = At(0.8),
           .title = "The long night in the far valley below the old pass"},
          {.start_us = At(0.8), .end_us = kDurationUs, .title = ""}};
}

testing::GoldenTolerance ToleranceFor(const RgbaImage& image) {
  return testing::GoldenTolerance{
      .exceeding_fraction =
          kThemePixelLimit / (static_cast<double>(image.size.width) *
                              static_cast<double>(image.size.height)),
      .mean = testing::kMeanLimit};
}

SDL_Event Motion(float x, float y, bool touch) {
  SDL_Event event{};
  event.motion.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.which = touch ? SDL_TOUCH_MOUSEID : 0;
  event.motion.x = x;
  event.motion.y = y;
  return event;
}

SDL_Event Button(SDL_EventType type, float x, float y, bool touch) {
  SDL_Event event{};
  event.button.type = type;
  event.button.which = touch ? SDL_TOUCH_MOUSEID : 0;
  event.button.button = SDL_BUTTON_LEFT;
  event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
  event.button.clicks = 1;
  event.button.x = x;
  event.button.y = y;
  return event;
}

class SeekPreviewGoldenTest : public UiGpuTest {
 protected:
  static std::unique_ptr<Rig> ThemeRig(
      std::string_view theme,
      std::vector<umbra::ui::AdTimelineMarker> marks = {}) {
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
        ThemeRequest{.id = absl::StrCat("cat.lux.theme.", theme),
                     .options = {},
                     .layout = {}});
    EXPECT_TRUE(opened.ok()) << opened.status();
    if (!opened.ok()) {
      return nullptr;
    }
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = 960;
    options.height = 540;
    options.config = PreviewSettingsPlayer().Config(opened->feed->Settings());
    options.config.theme_layout =
        opened->feed->SelectLayout("desktop", {}, diagnostics);
    options.ui.theme = opened->feed;
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return nullptr;
    }
    testing::DriverHarness& harness = rig->harness;
    harness.Prepare(true);
    harness.Send(
        umbra::ui::DurationChanged{.duration_us = kDurationUs, .live = false});
    harness.Send(
        umbra::ui::SeekableChanged{.start_us = 0, .end_us = kDurationUs});
    harness.Send(
        umbra::ui::BufferedChanged{.ranges = {umbra::ui::TimeRange{
                                       .start_us = 0, .end_us = kBufferedUs}}});
    harness.Send(umbra::ui::VolumeChanged{.volume = 0.7, .muted = false});
    harness.Send(umbra::ui::TimeUpdate{.position_us = kPositionUs,
                                       .anchor_us = harness.NowMicros()});
    harness.Send(umbra::ui::TogglePlay{});
    harness.Send(umbra::ui::PlaybackPaused{});
    harness.Send(umbra::ui::ChaptersChanged{.chapters = Chapters()});
    if (!marks.empty()) {
      harness.Send(umbra::ui::AdMarkersChanged{.markers = std::move(marks)});
    }
    Settle(*rig);
    return rig;
  }

  static void Settle(Rig& rig) {
    static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
    rig.harness.AdvanceMillis(kSettleMillis);
    static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
  }

  static Point OnLine(const Rig& rig, double fraction) {
    const ControlLayout* seek =
        rig.ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
    EXPECT_NE(seek, nullptr);
    if (seek == nullptr) {
      return {};
    }
    return Point{
        seek->track.x + (seek->track.width * static_cast<float>(fraction)),
        seek->track.Centre().y};
  }

  static void PointAt(Rig& rig, double fraction) {
    const Point at = OnLine(rig, fraction);
    const SDL_Event event = Motion(at.x, at.y, false);
    static_cast<void>(rig.ui->HandleEvent(event));
    Settle(rig);
  }

  static void Expect(const RgbaImage& image, std::string_view name) {
    testing::ExpectGolden(absl::StrCat("seek_preview_", name), image, Suffix(),
                          ToleranceFor(image));
  }

  static std::string Suffix() {
    return GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
               ? ""
               : "_" + penumbra::desktop::testing::BackendName(GetParam());
  }
};

TEST_P(SeekPreviewGoldenTest,
       EveryOfficialThemeShowsTheTimeAndChapterWhilePointing) {
  for (const std::string_view theme : kOfficialThemes) {
    SCOPED_TRACE(theme);
    const std::unique_ptr<Rig> rig = ThemeRig(theme);
    if (rig == nullptr) {
      return;
    }
    PointAt(*rig, 0.35);
    Expect(rig->Render(), absl::StrCat(theme, "_middle"));
  }
}

TEST_P(SeekPreviewGoldenTest, TheLabelStaysSixtyFromEachEndOfTheLine) {
  for (const std::string_view theme : {"dawn", "spectrum", "lantern"}) {
    SCOPED_TRACE(theme);
    const std::unique_ptr<Rig> rig = ThemeRig(theme);
    if (rig == nullptr) {
      return;
    }
    PointAt(*rig, 0.005);
    Expect(rig->Render(), absl::StrCat(theme, "_start"));
    PointAt(*rig, 0.995);
    Expect(rig->Render(), absl::StrCat(theme, "_end"));
  }
}

TEST_P(SeekPreviewGoldenTest, ALongNameEndsInAnEllipsis) {
  const std::unique_ptr<Rig> rig = ThemeRig("aurora");
  if (rig == nullptr) {
    return;
  }
  PointAt(*rig, 0.65);
  Expect(rig->Render(), "aurora_long_name");
  PointAt(*rig, 0.9);
  Expect(rig->Render(), "aurora_untitled");
}

TEST_P(SeekPreviewGoldenTest, AnAdMarkNotYetPlayedShowsAdBesideTheTime) {
  const std::unique_ptr<Rig> rig =
      ThemeRig("comet", {umbra::ui::AdTimelineMarker{
                            .start_us = At(0.6), .duration_us = 30'000'000}});
  if (rig == nullptr) {
    return;
  }
  PointAt(*rig, 0.605);
  Expect(rig->Render(), "comet_ad_mark");
}

TEST_P(SeekPreviewGoldenTest, AFingerDragShowsTheTimeOfThePlaceDragged) {
  for (const std::string_view theme : {"beam", "dawn", "laser", "spectrum"}) {
    SCOPED_TRACE(theme);
    const std::unique_ptr<Rig> rig = ThemeRig(theme);
    if (rig == nullptr) {
      return;
    }
    const Point from = OnLine(*rig, 0.3);
    const Point to = OnLine(*rig, 0.45);
    const SDL_Event press =
        Button(SDL_EVENT_MOUSE_BUTTON_DOWN, from.x, from.y, true);
    static_cast<void>(rig->ui->HandleEvent(press));
    const SDL_Event move = Motion(to.x, to.y, true);
    static_cast<void>(rig->ui->HandleEvent(move));
    Settle(*rig);
    Expect(rig->Render(), absl::StrCat(theme, "_finger"));
    const SDL_Event lift = Button(SDL_EVENT_MOUSE_BUTTON_UP, to.x, to.y, true);
    static_cast<void>(rig->ui->HandleEvent(lift));
  }
}

TEST_P(SeekPreviewGoldenTest, ItMovesNothingAndGoesWhenThePointerLeaves) {
  const std::unique_ptr<Rig> rig = ThemeRig("horizon");
  if (rig == nullptr) {
    return;
  }
  const Point near = OnLine(*rig, 0.35);
  const SDL_Event beside = Motion(near.x, near.y - 60, false);
  static_cast<void>(rig->ui->HandleEvent(beside));
  Settle(*rig);
  const RgbaImage before = rig->Render();
  std::vector<Rect> hits;
  for (const ControlLayout& control : rig->ui->GetLayout().controls) {
    hits.push_back(control.hit);
  }
  PointAt(*rig, 0.35);
  std::vector<Rect> pointed;
  for (const ControlLayout& control : rig->ui->GetLayout().controls) {
    pointed.push_back(control.hit);
  }
  EXPECT_EQ(pointed, hits);
  static_cast<void>(rig->ui->HandleEvent(beside));
  Settle(*rig);
  const RgbaImage after = rig->Render();
  const testing::Comparison difference =
      testing::Compare(after, before, testing::kPerPixelThreshold);
  EXPECT_EQ(difference.exceeding_fraction, 0);
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, SeekPreviewGoldenTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
