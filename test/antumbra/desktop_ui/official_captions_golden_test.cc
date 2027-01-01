#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/interface/port_types.h"
#include "player_fixture.h"
#include "scenarios.h"
#include "theme_caption_appearance.h"
#include "ui_rig.h"
#include "umbra/player/settings_access.h"
#include "umbra/player/text_track.h"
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
constexpr std::int64_t kHideMillis = 3500;
constexpr std::int64_t kSettleMillis = 400;
constexpr std::uint16_t kWhiteLuma = 235;
constexpr std::uint16_t kNeutralChroma = 128;
constexpr double kReadableContrast = 4.5;
constexpr double kChannelMax = 255.0;
constexpr std::string_view kLine = "The soft shadow keeps every word readable";

struct Size {
  std::string_view name;
  std::int32_t width = 0;
  std::int32_t height = 0;
};

constexpr std::array<Size, 5> kSizes = {{{"960", 960, 540},
                                         {"600", 600, 338},
                                         {"400", 400, 225},
                                         {"300", 300, 169},
                                         {"upright", 360, 640}}};

class CaptionSettingsPlayer final : public umbra::player::test::PlayerFixture {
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
    });
    Destroy();
    return config;
  }

 private:
  void TestBody() override {}
};

umbra::player::TextCue Cue() {
  umbra::player::TextCue cue;
  cue.start_time = 0;
  cue.end_time = 60;
  umbra::player::StyledTextRun run;
  run.text = std::string(kLine);
  cue.runs.push_back(std::move(run));
  return cue;
}

testing::GoldenTolerance ToleranceFor(const RgbaImage& image) {
  return testing::GoldenTolerance{
      .exceeding_fraction =
          kThemePixelLimit / (static_cast<double>(image.size.width) *
                              static_cast<double>(image.size.height)),
      .mean = testing::kMeanLimit};
}

double Linear(std::uint8_t channel) {
  const double value = static_cast<double>(channel) / kChannelMax;
  return value <= 0.04045 ? value / 12.92
                          : std::pow((value + 0.055) / 1.055, 2.4);
}

double Luminance(const RgbaImage& image, std::size_t offset) {
  return (0.2126 * Linear(image.pixels[offset])) +
         (0.7152 * Linear(image.pixels[offset + 1])) +
         (0.0722 * Linear(image.pixels[offset + 2]));
}

class OfficialCaptionsGoldenTest : public UiGpuTest {
 protected:
  static std::unique_ptr<Rig> ThemeRig(
      std::string_view theme, const Size& size,
      const penumbra::CaptionPreferences& preferences = {}) {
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
    options.width = size.width;
    options.height = size.height;
    options.config = CaptionSettingsPlayer().Config(opened->feed->Settings());
    options.config.theme_layout =
        opened->feed->SelectLayout("desktop", {}, diagnostics);
    options.ui.theme = opened->feed;
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return nullptr;
    }
    rig->ui->SetCaptionPreferences(preferences);
    rig->ui->SetCaptionAppearance(
        testing::ThemeCaptionAppearance(opened->feed->Settings()));
    rig->ui->SetCaptionCues({Cue()}, 0);
    return rig;
  }

  static RgbaImage Shown(Rig& rig) {
    testing::Paused(rig.harness);
    return Settle(rig);
  }

  static RgbaImage Hidden(Rig& rig) {
    testing::Playing(rig.harness);
    static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
    rig.harness.AdvanceMillis(kHideMillis);
    return Settle(rig);
  }

  static RgbaImage Settle(Rig& rig) {
    static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
    rig.harness.AdvanceMillis(kSettleMillis);
    static_cast<void>(rig.ui->Frame(rig.harness.NowMicros()));
    rig.harness.AdvanceMillis(kSettleMillis);
    return rig.Render();
  }

  static void WhitePicture(Rig& rig, const Size& size) {
    const auto& layout = rig.backdrop.Layout();
    for (std::int32_t y = 0; y < size.height; ++y) {
      for (std::int32_t x = 0; x < size.width; ++x) {
        rig.backdrop.SetLuma(x, y, kWhiteLuma);
      }
    }
    for (std::int32_t y = 0; y < layout.chroma_height; ++y) {
      for (std::int32_t x = 0; x < layout.chroma_width; ++x) {
        rig.backdrop.SetChroma(x, y, kNeutralChroma, kNeutralChroma);
      }
    }
  }

  static void ExpectClearOfTheControls(const Rig& rig, const Size& size) {
    const Layout& layout = rig.ui->GetLayout();
    ASSERT_TRUE(layout.captions.has_value());
    const float captions_bottom =
        static_cast<float>(size.height) - layout.captions->shown;
    for (const umbra::ui::ControlId id :
         {umbra::ui::ControlId::kSeekBar, umbra::ui::ControlId::kPlayPause,
          umbra::ui::ControlId::kSettings,
          umbra::ui::ControlId::kFullscreen}) {
      const ControlLayout* control = layout.Find(id);
      if (control == nullptr) {
        continue;
      }
      const Rect& drawn =
          id == umbra::ui::ControlId::kSeekBar ? control->track : control->icon;
      EXPECT_LE(captions_bottom, drawn.y) << static_cast<int>(id);
    }
  }

  void Expect(const RgbaImage& image, std::string_view name) {
    testing::ExpectGolden(absl::StrCat("official_captions_", name), image,
                          Suffix(), ToleranceFor(image));
  }

  static std::string Suffix() {
    return GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
               ? ""
               : "_" + penumbra::desktop::testing::BackendName(GetParam());
  }
};

TEST_P(OfficialCaptionsGoldenTest, DawnCaptionsAtEverySizeShownAndHidden) {
  for (const Size& size : kSizes) {
    SCOPED_TRACE(size.name);
    {
      const std::unique_ptr<Rig> rig = ThemeRig("dawn", size);
      if (rig == nullptr) {
        return;
      }
      Expect(Shown(*rig), absl::StrCat("dawn_", size.name, "_shown"));
      ExpectClearOfTheControls(*rig, size);
    }
    const std::unique_ptr<Rig> rig = ThemeRig("dawn", size);
    if (rig == nullptr) {
      return;
    }
    Expect(Hidden(*rig), absl::StrCat("dawn_", size.name, "_hidden"));
  }
}

TEST_P(OfficialCaptionsGoldenTest, WhiteCaptionsStayReadableOverAWhitePicture) {
  const std::unique_ptr<Rig> rig = ThemeRig("dawn", kSizes.front());
  if (rig == nullptr) {
    return;
  }
  WhitePicture(*rig, kSizes.front());
  const RgbaImage image = Hidden(*rig);
  Expect(image, "white_picture");
  const std::size_t width = image.size.width;
  const std::size_t height = image.size.height;
  double darkest = 1.0;
  double text = 0.0;
  for (std::size_t y = height / 2; y < height; ++y) {
    for (std::size_t x = 0; x < width; ++x) {
      const double luminance = Luminance(image, ((y * width) + x) * 4);
      darkest = std::min(darkest, luminance);
      text = std::max(text, luminance);
    }
  }
  const double contrast = (text + 0.05) / (darkest + 0.05);
  RecordProperty("halo_contrast", std::to_string(contrast));
  std::cout << "text against its shadow: " << contrast << " to 1\n";
  EXPECT_GE(contrast, kReadableContrast);
}

TEST_P(OfficialCaptionsGoldenTest, EachRequiredPreferenceWinsOnItsOwn) {
  penumbra::CaptionPreferences box;
  box.background_color = penumbra::CaptionColor{.red = 0, .green = 0, .blue = 0};
  box.background_opacity = 1.0;
  penumbra::CaptionPreferences colour;
  colour.text_color =
      penumbra::CaptionColor{.red = 255, .green = 232, .blue = 0};
  penumbra::CaptionPreferences size;
  size.font_size_scale = 1.5;
  penumbra::CaptionPreferences edge;
  edge.edge_style = penumbra::CaptionEdgeStyle::kUniform;
  const std::array<std::pair<std::string_view, penumbra::CaptionPreferences>,
                   4>
      cases = {{{"box", box},
                {"colour", colour},
                {"size", size},
                {"edge", edge}}};
  for (const auto& [name, preferences] : cases) {
    SCOPED_TRACE(name);
    const std::unique_ptr<Rig> rig =
        ThemeRig("dawn", kSizes.front(), preferences);
    if (rig == nullptr) {
      return;
    }
    Expect(Hidden(*rig), absl::StrCat("required_", name));
  }
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, OfficialCaptionsGoldenTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
