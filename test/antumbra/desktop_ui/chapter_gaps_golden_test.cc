#include <SDL3/SDL_events.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "driver_harness.h"
#include "golden_expect.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/layout.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "player_fixture.h"
#include "test_frames.h"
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
constexpr float kPointedFraction = 0.65F;
constexpr std::array<std::string_view, 17> kOfficialThemes = {
    "aurora",  "beam",     "comet", "dawn",     "daylight", "eclipse",
    "firefly", "glimmer",  "haze",  "horizon",  "lantern",  "laser",
    "lumen",   "meridian", "opal",  "spectrum", "twilight"};

class ChapterSettingsPlayer final : public umbra::player::test::PlayerFixture {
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

std::vector<umbra::ui::Chapter> FourChapters() {
  return {{.start_us = 0, .end_us = At(0.2), .title = "Arrival"},
          {.start_us = At(0.2), .end_us = At(0.5), .title = "The valley"},
          {.start_us = At(0.5), .end_us = At(0.8), .title = "Night"},
          {.start_us = At(0.8), .end_us = kDurationUs, .title = ""}};
}

testing::GoldenTolerance ToleranceFor(const RgbaImage& image) {
  return testing::GoldenTolerance{
      .exceeding_fraction =
          kThemePixelLimit / (static_cast<double>(image.size.width) *
                              static_cast<double>(image.size.height)),
      .mean = testing::kMeanLimit};
}

class ChapterGapsGoldenTest : public UiGpuTest {
 protected:
  static std::unique_ptr<Rig> ThemeRig(std::string_view theme, bool chapters,
                                       std::int64_t position_us = kPositionUs) {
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
    options.config = ChapterSettingsPlayer().Config(opened->feed->Settings());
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
    harness.Send(umbra::ui::TimeUpdate{.position_us = position_us,
                                       .anchor_us = harness.NowMicros()});
    harness.Send(umbra::ui::TogglePlay{});
    harness.Send(umbra::ui::PlaybackPaused{});
    if (chapters) {
      harness.Send(umbra::ui::ChaptersChanged{.chapters = FourChapters()});
    }
    static_cast<void>(rig->ui->Frame(harness.NowMicros()));
    harness.AdvanceMillis(kSettleMillis);
    return rig;
  }

  static std::string Suffix() {
    return GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
               ? ""
               : "_" + penumbra::desktop::testing::BackendName(GetParam());
  }
};

TEST_P(ChapterGapsGoldenTest, EveryOfficialThemeCutsTheLineAtRestAndAwake) {
  for (const std::string_view theme : kOfficialThemes) {
    SCOPED_TRACE(theme);
    const std::unique_ptr<Rig> rig = ThemeRig(theme, true);
    if (rig == nullptr) {
      return;
    }
    const RgbaImage rest = rig->Render();
    testing::ExpectGolden(absl::StrCat("chapter_gaps_", theme, "_rest"), rest,
                          Suffix(), ToleranceFor(rest));
    const ControlLayout* seek =
        rig->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
    ASSERT_NE(seek, nullptr);
    SDL_MouseMotionEvent motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.x = seek->track.x + (seek->track.width * kPointedFraction);
    motion.y = seek->track.Centre().y;
    SDL_Event event{};
    std::memcpy(&event, &motion, sizeof(motion));
    static_cast<void>(rig->ui->HandleEvent(event));
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(kSettleMillis);
    const RgbaImage awake = rig->Render();
    testing::ExpectGolden(absl::StrCat("chapter_gaps_", theme, "_awake"), awake,
                          Suffix(), ToleranceFor(awake));
  }
}

void FillBackdrop(penumbra::desktop::testing::TestFrame& frame, int width,
                  int height) {
  constexpr std::uint16_t kYellowLuma = 219;
  constexpr std::uint16_t kYellowBlue = 16;
  constexpr std::uint16_t kYellowRed = 138;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      frame.SetLuma(x, y, kYellowLuma);
    }
  }
  for (int y = 0; y < height / 2; ++y) {
    for (int x = 0; x < width / 2; ++x) {
      frame.SetChroma(x, y, kYellowBlue, kYellowRed);
    }
  }
}

struct Pixel {
  int x = 0;
  int y = 0;
};

int ChannelDistance(const RgbaImage& first, Pixel first_at,
                    const RgbaImage& second, Pixel second_at) {
  const auto offset = [](const RgbaImage& image, Pixel at) {
    return ((static_cast<std::size_t>(at.y) * image.size.width) + at.x) * 4;
  };
  const std::size_t first_offset = offset(first, first_at);
  const std::size_t second_offset = offset(second, second_at);
  int largest = 0;
  for (std::size_t channel = 0; channel < 3; ++channel) {
    largest =
        std::max(largest, std::abs(first.pixels.at(first_offset + channel) -
                                   second.pixels.at(second_offset + channel)));
  }
  return largest;
}

TEST_P(ChapterGapsGoldenTest, TheBrightPictureShowsThroughTheGap) {
  constexpr int kWidth = 960;
  constexpr int kHeight = 540;
  constexpr int kLineDifference = 40;
  constexpr int kGapDifference = 12;
  constexpr float kBeside = 6;
  for (const std::string_view theme : {"dawn", "spectrum", "lantern"}) {
    SCOPED_TRACE(theme);
    const std::unique_ptr<Rig> plain = ThemeRig(theme, false, At(0.9));
    const std::unique_ptr<Rig> cut = ThemeRig(theme, true, At(0.9));
    if (plain == nullptr || cut == nullptr) {
      return;
    }
    FillBackdrop(plain->backdrop, kWidth, kHeight);
    FillBackdrop(cut->backdrop, kWidth, kHeight);
    const RgbaImage without = plain->Render();
    const RgbaImage with = cut->Render();
    const ControlLayout* seek =
        cut->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
    ASSERT_NE(seek, nullptr);
    const float scale = static_cast<float>(with.size.width) / kWidth;
    const int y = static_cast<int>(
        std::lround((seek->track.y + (seek->track.height / 2)) * scale));
    for (const double boundary : {0.2, 0.5, 0.8}) {
      SCOPED_TRACE(boundary);
      const int x = static_cast<int>(std::lround(
          (seek->track.x + (seek->track.width * static_cast<float>(boundary))) *
          scale));
      const Pixel gap{.x = x, .y = y};
      const Pixel beside{.x = static_cast<int>(std::lround(
                             (seek->track.Right() + kBeside) * scale)),
                         .y = y};
      EXPECT_GT(ChannelDistance(with, gap, without, gap), kLineDifference);
      EXPECT_LE(ChannelDistance(with, gap, with, beside), kGapDifference);
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, ChapterGapsGoldenTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
