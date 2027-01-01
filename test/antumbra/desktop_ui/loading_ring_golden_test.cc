#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "player_fixture.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/player/settings_access.h"
#include "umbra/player_ui/player_ui_adapter.h"
#include "umbra/theme/feed.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using penumbra::desktop::RgbaImage;
using testing::Rig;
using testing::RigOptions;
using testing::UiGpuTest;

constexpr double kThemePixelLimit = 48;

class LoadingRingSettingsPlayer final
    : public umbra::player::test::PlayerFixture {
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

struct Picture {
  std::string_view theme;
  int width = 0;
  int height = 0;
};

constexpr std::array<Picture, 13> kPictures = {{
    {.theme = "daylight", .width = 200, .height = 113},
    {.theme = "daylight", .width = 300, .height = 169},
    {.theme = "daylight", .width = 400, .height = 225},
    {.theme = "daylight", .width = 560, .height = 315},
    {.theme = "daylight", .width = 960, .height = 540},
    {.theme = "daylight", .width = 390, .height = 693},
    {.theme = "dawn", .width = 200, .height = 113},
    {.theme = "dawn", .width = 300, .height = 169},
    {.theme = "dawn", .width = 400, .height = 225},
    {.theme = "dawn", .width = 560, .height = 315},
    {.theme = "dawn", .width = 960, .height = 540},
    {.theme = "dawn", .width = 390, .height = 693},
    {.theme = "laser", .width = 960, .height = 540},
}};

class LoadingRingGoldenTest : public UiGpuTest {};

TEST_P(LoadingRingGoldenTest, TheRingAtEachWidthWithAndWithoutADisc) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  for (const Picture& picture : kPictures) {
    const std::string name = absl::StrCat("loading_ring_", picture.theme, "_",
                                          picture.width, "x", picture.height);
    SCOPED_TRACE(name);
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
        ThemeRequest{.id = absl::StrCat("cat.lux.theme.", picture.theme),
                     .options = {},
                     .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = picture.width;
    options.height = picture.height;
    options.config =
        LoadingRingSettingsPlayer().Config(opened->feed->Settings());
    options.config.theme_layout =
        opened->feed->SelectLayout("desktop", {}, diagnostics);
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Buffering(rig->harness);
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(250);
    const RgbaImage image = rig->Render();
    testing::ExpectGolden(
        name, image, suffix,
        testing::GoldenTolerance{
            .exceeding_fraction =
                kThemePixelLimit / (static_cast<double>(image.size.width) *
                                    static_cast<double>(image.size.height)),
            .mean = testing::kMeanLimit});
  }
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, LoadingRingGoldenTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
