#include <SDL3/SDL_events.h>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "offscreen_presenter.h"
#include "player_fixture.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/player/settings_access.h"
#include "umbra/player_ui/player_ui_adapter.h"
#include "umbra/theme/feed.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using testing::Rig;
using testing::RigOptions;
using testing::UiGpuTest;
using umbra::ui::ControlId;

constexpr float kNear = 0.6F;
constexpr float kSidewaysLength = 96;
constexpr float kSharedRowLength = 84;
constexpr float kCompactLength = 72;
constexpr float kNarrowLength = 58;
constexpr float kShortestLength = 44;
constexpr float kLengthStep = 4;
constexpr float kSpeakerGap = 13;
constexpr float kHalfIconBox = 12;
constexpr float kMargin = 5;
constexpr float kUpwardsLength = 96;
constexpr std::int64_t kSettleMillis = 400;
constexpr std::int64_t kStepMillis = 16;
constexpr std::int64_t kLongerThanHidingMillis = 6000;
constexpr float kGrabThickness = 38;
constexpr float kSpareFraction = 0.05F;
constexpr int kPathSteps = 12;

enum class Position {
  kBesidePlaySideways,
  kRightGroupSideways,
  kBesidePlayUpwards,
  kRightGroupUpwards
};

struct Theme {
  std::string_view path;
  Position position;
};

constexpr std::array<Theme, 17> kThemes = {{
    {"dawn", Position::kBesidePlaySideways},
    {"aurora", Position::kBesidePlaySideways},
    {"daylight", Position::kBesidePlaySideways},
    {"twilight", Position::kBesidePlaySideways},
    {"comet", Position::kBesidePlaySideways},
    {"eclipse", Position::kRightGroupSideways},
    {"spectrum", Position::kRightGroupSideways},
    {"opal", Position::kRightGroupSideways},
    {"horizon", Position::kRightGroupSideways},
    {"glimmer", Position::kRightGroupSideways},
    {"lantern", Position::kBesidePlayUpwards},
    {"meridian", Position::kBesidePlayUpwards},
    {"beam", Position::kBesidePlayUpwards},
    {"laser", Position::kRightGroupUpwards},
    {"lumen", Position::kRightGroupUpwards},
    {"haze", Position::kRightGroupUpwards},
    {"firefly", Position::kRightGroupUpwards},
}};

struct Window {
  std::int32_t width = 0;
  std::int32_t height = 0;
};

constexpr std::array<Window, 3> kWindows = {
    {{960, 540}, {600, 338}, {400, 225}}};

class VolumeSettingsPlayer final : public umbra::player::test::PlayerFixture {
 public:
  umbra::ui::UiConfig Config(std::string_view theme_settings,
                             umbra::ui::Layout kind) {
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
      config = umbra::player_ui::UiConfigFromSettings(*player_, kind, false);
      umbra::player_ui::ApplyThemeClock(config, theme_settings, 1);
    });
    Destroy();
    return config;
  }

 private:
  void TestBody() override {}
};

bool Upwards(Position position) {
  return position == Position::kBesidePlayUpwards ||
         position == Position::kRightGroupUpwards;
}

bool BesidePlay(Position position) {
  return position == Position::kBesidePlaySideways ||
         position == Position::kBesidePlayUpwards;
}

float TableLength(std::int32_t width, bool shares_row) {
  if (width < 480) {
    return kNarrowLength;
  }
  if (width < 620) {
    return kCompactLength;
  }
  return shares_row ? kSharedRowLength : kSidewaysLength;
}

SDL_Event Motion(Point at) {
  SDL_Event event{};
  event.motion.type = SDL_EVENT_MOUSE_MOTION;
  event.motion.x = at.x;
  event.motion.y = at.y;
  return event;
}

class VolumePositionsTest : public UiGpuTest {
 protected:
  static std::unique_ptr<Rig> ThemeRig(
      std::string_view path, const Window& window,
      umbra::ui::Layout kind = umbra::ui::Layout::kDesktop) {
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
        ThemeRequest{.id = absl::StrCat("cat.lux.theme.", path),
                     .options = {},
                     .layout = {}});
    EXPECT_TRUE(opened.ok()) << opened.status();
    if (!opened.ok()) {
      return nullptr;
    }
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = window.width;
    options.height = window.height;
    options.config =
        VolumeSettingsPlayer().Config(opened->feed->Settings(), kind);
    options.config.theme_layout = opened->feed->SelectLayout(
        kind == umbra::ui::Layout::kTv ? "tv" : "desktop", {}, diagnostics);
    options.ui.theme = opened->feed;
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return nullptr;
    }
    testing::Paused(rig->harness);
    Settle(*rig);
    return rig;
  }

  static void Step(Rig& rig, Point at) {
    static_cast<void>(rig.ui->HandleEvent(Motion(at)));
    rig.harness.AdvanceMillis(kStepMillis);
    static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
  }

  static void Rest(Rig& rig, std::int64_t millis) {
    for (std::int64_t spent = 0; spent < millis; spent += kStepMillis) {
      rig.harness.AdvanceMillis(kStepMillis);
      static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
    }
  }

  static void Settle(Rig& rig) {
    static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
    rig.harness.AdvanceMillis(kSettleMillis);
    static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
  }
};

TEST_P(VolumePositionsTest, EachOfficialThemeOpensItsVolumeInItsPlaceAndSize) {
  for (const Theme& theme : kThemes) {
    for (const Window& window : kWindows) {
      SCOPED_TRACE(absl::StrCat(theme.path, " ", window.width));
      const std::unique_ptr<Rig> rig = ThemeRig(theme.path, window);
      if (rig == nullptr) {
        return;
      }
      const ControlLayout* closed =
          rig->ui->GetLayout().Find(ControlId::kMute);
      ASSERT_NE(closed, nullptr);
      const Rect speaker_before = closed->icon;
      rig->harness.Send(umbra::ui::FocusControl{.id = ControlId::kVolume});
      Settle(*rig);
      const Layout& layout = rig->ui->GetLayout();
      const ControlLayout* speaker = layout.Find(ControlId::kMute);
      const ControlLayout* volume = layout.Find(ControlId::kVolume);
      ASSERT_NE(speaker, nullptr);
      ASSERT_NE(volume, nullptr);
      const float middle = static_cast<float>(window.width) / 2;
      EXPECT_EQ(speaker->icon.Centre().x < middle, BesidePlay(theme.position));
      const bool upwards = Upwards(theme.position) && window.width >= 480;
      EXPECT_EQ(volume->vertical, upwards);
      if (upwards) {
        EXPECT_NEAR(volume->track.height, kUpwardsLength, kNear);
        EXPECT_NEAR(volume->track.Centre().x, speaker->icon.Centre().x, kNear);
        EXPECT_LE(volume->track.Bottom(), speaker->icon.y);
        EXPECT_NEAR(speaker->icon.x, speaker_before.x, kNear);
        continue;
      }
      const ControlLayout* seek = layout.Find(ControlId::kSeekBar);
      const bool shares_row =
          seek != nullptr &&
          std::abs(seek->track.Centre().y - volume->track.Centre().y) <
              volume->hit.height / 2;
      const float wanted = TableLength(window.width, shares_row);
      const float length = volume->track.width;
      EXPECT_LE(length, wanted + kNear);
      EXPECT_GE(length, kShortestLength - kNear);
      const float shortened = wanted - length;
      EXPECT_NEAR(std::fmod(std::round(shortened), kLengthStep), 0, kNear);
      EXPECT_NEAR(volume->track.x - (speaker->icon.Centre().x + kHalfIconBox),
                  kSpeakerGap, kNear);
      EXPECT_GT(volume->track.x, speaker->icon.Centre().x);
      if (BesidePlay(theme.position)) {
        EXPECT_NEAR(speaker->icon.x, speaker_before.x, kNear);
      } else if (theme.position == Position::kRightGroupSideways) {
        EXPECT_NEAR(speaker_before.x - speaker->icon.x,
                    length + kSpeakerGap + kMargin, kNear);
      }
    }
  }
}

TEST_P(VolumePositionsTest, TheSliderIsThickToHitReachesBothEndsAndStaysOpen) {
  for (const Theme& theme : kThemes) {
    for (const Window& window : kWindows) {
      SCOPED_TRACE(absl::StrCat(theme.path, " ", window.width));
      const std::unique_ptr<Rig> rig = ThemeRig(theme.path, window);
      if (rig == nullptr) {
        return;
      }
      testing::Playing(rig->harness);
      const ControlLayout* closed =
          rig->ui->GetLayout().Find(ControlId::kMute);
      ASSERT_NE(closed, nullptr);
      const Point speaker = closed->icon.Centre();
      Step(*rig, speaker);
      Rest(*rig, kSettleMillis);
      const ControlLayout* volume = rig->ui->GetLayout().Find(ControlId::kVolume);
      ASSERT_NE(volume, nullptr);
      const Rect line = volume->track;
      const Rect hit = volume->hit;
      const float length = volume->vertical ? line.height : line.width;
      const float thickness = volume->vertical ? hit.width : hit.height;
      const bool above_an_edge_seek_line =
          !volume->vertical &&
          (theme.path == "beam" || theme.path == "laser");
      if (!above_an_edge_seek_line) {
        EXPECT_GE(thickness, kGrabThickness);
      }
      const float spare = length * kSpareFraction;
      if (volume->vertical) {
        EXPECT_LE(hit.y, line.y - spare);
        EXPECT_GE(hit.Bottom(), line.Bottom() + spare);
      } else {
        EXPECT_LE(hit.x, line.x - spare);
        EXPECT_GE(hit.Right(), line.Right() + spare);
      }
      const Point start = rig->ui->GetLayout().Find(ControlId::kMute)->icon.Centre();
      const Point end = line.Centre();
      for (int step = 1; step <= kPathSteps; ++step) {
        const float along = static_cast<float>(step) / kPathSteps;
        Step(*rig, Point{start.x + ((end.x - start.x) * along),
                         start.y + ((end.y - start.y) * along)});
        ASSERT_NE(rig->ui->GetLayout().Find(ControlId::kVolume), nullptr)
            << "closed on the way, step " << step;
      }
    }
  }
}

TEST_P(VolumePositionsTest, ASmallPlayerStaysAwakeWhileThePointerIsOnAnUpwardsSlider) {
  constexpr Window kSmall{600, 338};
  for (const Theme& theme : kThemes) {
    if (!Upwards(theme.position)) {
      continue;
    }
    SCOPED_TRACE(theme.path);
    const std::unique_ptr<Rig> rig = ThemeRig(theme.path, kSmall);
    if (rig == nullptr) {
      return;
    }
    testing::Playing(rig->harness);
    const ControlLayout* speaker = rig->ui->GetLayout().Find(ControlId::kMute);
    ASSERT_NE(speaker, nullptr);
    Step(*rig, speaker->icon.Centre());
    Rest(*rig, kSettleMillis);
    const ControlLayout* volume = rig->ui->GetLayout().Find(ControlId::kVolume);
    ASSERT_NE(volume, nullptr);
    ASSERT_TRUE(volume->vertical);
    const Point on_slider = volume->track.Centre();
    Step(*rig, on_slider);
    Rest(*rig, kLongerThanHidingMillis);
    const Layout& layout = rig->ui->GetLayout();
    EXPECT_TRUE(layout.InBand(on_slider));
    EXPECT_NE(layout.Find(ControlId::kVolume), nullptr);
    EXPECT_NE(layout.Find(ControlId::kPlayPause), nullptr);
  }
}

TEST_P(VolumePositionsTest, ATelevisionShowsNeitherSpeakerNorSlider) {
  for (const Theme& theme : kThemes) {
    SCOPED_TRACE(theme.path);
    const std::unique_ptr<Rig> rig =
        ThemeRig(theme.path, Window{1920, 1080}, umbra::ui::Layout::kTv);
    if (rig == nullptr) {
      return;
    }
    rig->harness.Send(umbra::ui::FocusControl{.id = ControlId::kVolume});
    Settle(*rig);
    EXPECT_EQ(rig->ui->GetLayout().Find(ControlId::kMute), nullptr);
    EXPECT_EQ(rig->ui->GetLayout().Find(ControlId::kVolume), nullptr);
  }
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, VolumePositionsTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
