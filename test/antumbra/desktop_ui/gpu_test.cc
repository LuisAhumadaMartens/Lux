#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_touch.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "driver_harness.h"
#include "fake_port.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/caption_frame.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/desktop_port.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "scenarios.h"
#include "test_frames.h"
#include "theme_fixture.h"
#include "ui_rig.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/player/ass_parser.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/settings_access.h"
#include "umbra/player/text_track.h"
#include "umbra/text/caption_style.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/svg_icon.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"
#include "umbra/ui/player_menu.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/ui_player.h"
#ifdef LUX_TEST_THEME_FONTS
#include "umbra/theme/store.h"
#include "umbra/theme/theme_files.h"
#endif

namespace lux::desktop_ui {
namespace {

using penumbra::desktop::RgbaImage;
using testing::ExpectGolden;
using testing::kExceedingFractionLimit;
using testing::kMeanLimit;
using testing::Rig;
using testing::RigOptions;
using testing::UiGpuTest;

RigOptions Options() { return RigOptions{}; }

std::vector<std::uint8_t> Pixel(const RgbaImage& image, int x, int y) {
  const std::size_t offset = ((static_cast<std::size_t>(y) *
                               static_cast<std::size_t>(image.size.width)) +
                              static_cast<std::size_t>(x)) *
                             4;
  return {image.pixels.at(offset), image.pixels.at(offset + 1),
          image.pixels.at(offset + 2)};
}

std::uint8_t Channel(double value) {
  return static_cast<std::uint8_t>(std::lround(value * 255.0));
}

class DesktopUiGoldenTest : public UiGpuTest {
 protected:
  static void RunGolden(const std::string& name,
                        void (*scenario)(testing::DriverHarness&),
                        const RigOptions& options = Options()) {
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    scenario(rig->harness);
    ExpectGolden(name, rig->Render());
  }
};

umbra::player::TextCue CaptionCue(std::string text) {
  umbra::player::TextCue cue;
  cue.start_time = 0;
  cue.end_time = 1;
  umbra::player::StyledTextRun run;
  run.text = std::move(text);
  cue.runs.push_back(std::move(run));
  return cue;
}

TEST_P(DesktopUiGoldenTest, TheUpNextCardAtEachWidth) {
  struct Frame {
    std::int32_t width;
    std::int32_t height;
  };
  for (const Frame frame :
       {Frame{.width = 960, .height = 540}, Frame{.width = 600, .height = 338},
        Frame{.width = 400, .height = 225},
        Frame{.width = 390, .height = 693}}) {
    RigOptions options = Options();
    options.width = frame.width;
    options.height = frame.height;
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Start(rig->harness);
    rig->harness.Send(umbra::ui::TimeUpdate{
        .position_us = 600'000'000, .anchor_us = rig->harness.NowMicros()});
    rig->ui->SetNextVideo(testing::NextCard());
    rig->harness.Send(umbra::ui::ReportUpNext{.available = true});
    rig->harness.Send(umbra::ui::PlaybackEnded{});
    static_cast<void>(rig->Render());
    rig->harness.AdvanceMillis(3000);
    ExpectGolden("up_next_" + std::to_string(frame.width) + "x" +
                     std::to_string(frame.height),
                 rig->Render());
  }
}

TEST_P(DesktopUiGoldenTest, AFinishedLiveStreamAtEachWidth) {
  for (const std::int32_t width : {960, 400}) {
    RigOptions options = Options();
    options.width = width;
    options.height = width * 9 / 16;
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    rig->harness.Send(umbra::ui::LoadStarted{});
    rig->harness.Send(
        umbra::ui::DurationChanged{.duration_us = 0, .live = true});
    rig->harness.Send(umbra::ui::CanPlay{});
    rig->harness.Send(umbra::ui::TogglePlay{});
    rig->harness.Send(umbra::ui::PlaybackStarted{});
    rig->harness.Send(umbra::ui::PlaybackEnded{});
    static_cast<void>(rig->Render());
    rig->harness.AdvanceMillis(1000);
    ExpectGolden("live_ended_" + std::to_string(width), rig->Render());
  }
}

TEST_P(DesktopUiGoldenTest, ReducedMotionStopsTheChromeFade) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  EXPECT_GT(rig->ui->CurrentStyle().fade_us, 0);
  rig->ui->SetReducedMotion(true);
  EXPECT_EQ(rig->ui->CurrentStyle().fade_us, 0);
  EXPECT_EQ(rig->ui->CurrentStyle().spinner_period_us, 0);
  rig->ui->SetReducedMotion(false);
  EXPECT_GT(rig->ui->CurrentStyle().fade_us, 0);
}

std::vector<std::uint8_t> ReadCaptionFixture(const std::string& name) {
  std::ifstream stream(std::string(LUX_UI_CAPTION_FIXTURE_DIR) + "/" + name,
                       std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

std::size_t GlyphsOfFace(const DrawList& list, std::size_t face_id) {
  std::size_t count = 0;
  for (const DrawCommand& command : list.Commands()) {
    const auto* glyph = std::get_if<GlyphCommand>(&command);
    count += glyph != nullptr && glyph->face_id == face_id ? 1U : 0U;
  }
  return count;
}

#ifdef LUX_TEST_THEME_FONTS
std::shared_ptr<umbra::theme::ThemeFeed> InheritingDefaultTheme() {
  static auto kStore = umbra::theme::MakeRuntimeThemeStore({}, nullptr);
  std::string bundle = testing::DefaultBundle();
  const auto replace = [&bundle](std::string_view from, std::string_view to) {
    const std::size_t at = bundle.find(from);
    EXPECT_NE(at, std::string::npos) << from;
    if (at != std::string::npos) {
      bundle.replace(at, from.size(), to);
    }
  };
  replace(R"("$value":"{typography.font_family.player}")",
          R"("$value":["inherit","system"])");
  replace(R"("id":"cat.lux.theme.dawn")", R"("id":"cat.example.inherited")");
  umbra::theme::RegistrationRequest request;
  request.bundle = bundle;
  std::vector<umbra::theme::Diagnostic> diagnostics;
  umbra::theme::RegisteredTheme registered;
  EXPECT_TRUE(kStore->Register(request, registered, diagnostics));
  umbra::theme::ThemeSelection selection;
  selection.id = registered.id;
  return kStore->Open(selection, diagnostics);
}

TEST_P(DesktopUiGoldenTest, SwitchingToARegisteredThemeInstallsItsFontStack) {
  auto rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  std::ifstream file(LUX_TEST_THEME_FONTS, std::ios::binary);
  const std::string bundle{std::istreambuf_iterator<char>(file),
                           std::istreambuf_iterator<char>()};
  auto store = umbra::theme::MakeRuntimeThemeStore({}, nullptr);
  umbra::theme::RegistrationRequest request;
  request.bundle = bundle;
  std::vector<umbra::theme::Diagnostic> diagnostics;
  umbra::theme::RegisteredTheme registered;
  ASSERT_TRUE(store->Register(request, registered, diagnostics));
  umbra::theme::ThemeSelection selection;
  selection.id = registered.id;
  auto feed = store->Open(selection, diagnostics);
  ASSERT_NE(feed, nullptr);

  testing::Playing(rig->harness);
  rig->Render();
  EXPECT_EQ(GlyphsOfFace(rig->ui->GetDrawList(), kSystemFaceId), 0U);
  ASSERT_TRUE(rig->ui->SetTheme(std::move(feed), {}).ok());
  rig->Render();
  EXPECT_GT(GlyphsOfFace(rig->ui->GetDrawList(), kSystemFaceId), 0U);
  ASSERT_TRUE(rig->ui->SetTheme(testing::DefaultTheme().feed, {}).ok());
  rig->Render();
  EXPECT_EQ(GlyphsOfFace(rig->ui->GetDrawList(), kSystemFaceId), 0U);
}
#endif

#ifdef LUX_TEST_THEME_FONTS
TEST_P(DesktopUiGoldenTest,
       AnInterfaceFontReplacesTheBundledFontOnTheNextFrame) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  ASSERT_TRUE(rig->ui->SetTheme(InheritingDefaultTheme(), {}).ok());
  testing::Playing(rig->harness);
  rig->ui->Frame(0);
  const DrawList bundled = rig->ui->GetDrawList();
  EXPECT_EQ(GlyphsOfFace(bundled, kSystemFaceId), 0U);
  ASSERT_TRUE(
      rig->ui
          ->SetInterfaceFont(ReadCaptionFixture("noto_sans_hebrew_subset.ttf"))
          .ok());
  rig->ui->Frame(0);
  EXPECT_NE(rig->ui->GetDrawList(), bundled);
  EXPECT_GT(GlyphsOfFace(rig->ui->GetDrawList(), kSystemFaceId), 0U);
  ASSERT_TRUE(rig->ui->SetInterfaceFont({}).ok());
  rig->ui->Frame(0);
  EXPECT_EQ(rig->ui->GetDrawList(), bundled);
}

TEST_P(DesktopUiGoldenTest, AnOfficialThemeKeepsItsOwnFontOverAnInterfaceFont) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  testing::Playing(rig->harness);
  rig->ui->Frame(0);
  const DrawList own = rig->ui->GetDrawList();
  ASSERT_TRUE(
      rig->ui
          ->SetInterfaceFont(ReadCaptionFixture("noto_sans_hebrew_subset.ttf"))
          .ok());
  rig->ui->Frame(0);
  EXPECT_EQ(rig->ui->GetDrawList(), own);
}
#endif

TEST_P(DesktopUiGoldenTest, AFadingNoticeKeepsAskingForFrames) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  const auto frame = [&rig] {
    return rig->ui->Frame(rig->harness.NowMicros());
  };
  testing::Paused(rig->harness);
  frame();
  rig->harness.AdvanceMillis(1000);
  ASSERT_FALSE(frame());

  rig->harness.Send(umbra::ui::PlaybackWarned{
      .code = umbra::base::ErrorCode::kCapabilityChanged,
      .severity = umbra::base::ErrorSeverity::kDegraded,
      .retryable = false,
      .sequence = 1});
  EXPECT_TRUE(frame());
  rig->harness.AdvanceMillis(1000);
  EXPECT_FALSE(frame());

  rig->harness.Send(umbra::ui::DismissNotice{});
  EXPECT_TRUE(frame());
  rig->harness.AdvanceMillis(1000);
  EXPECT_FALSE(frame());
}

TEST_P(DesktopUiGoldenTest, AnUnreadableInterfaceFontKeepsTheCurrentFonts) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  testing::Playing(rig->harness);
  rig->ui->Frame(0);
  const DrawList before = rig->ui->GetDrawList();
  EXPECT_FALSE(rig->ui->SetInterfaceFont({1, 2, 3, 4}).ok());
  EXPECT_FALSE(rig->ui->SetSystemFont({1, 2, 3, 4}).ok());
  rig->ui->Frame(0);
  EXPECT_EQ(rig->ui->GetDrawList(), before);
}

#ifdef LUX_TEST_THEME_FONTS
TEST_P(DesktopUiGoldenTest,
       ACaptionInAScriptTheFirstFontLacksUsesTheSystemFont) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  ASSERT_TRUE(rig->ui->SetTheme(InheritingDefaultTheme(), {}).ok());
  testing::Playing(rig->harness);
  ASSERT_TRUE(
      rig->ui->SetSystemFont(ReadCaptionFixture("noto_sans_arabic_subset.ttf"))
          .ok());
  ASSERT_TRUE(rig->ui
                  ->SetInterfaceFont(std::vector<std::uint8_t>(
                      EmbeddedFontData().begin(), EmbeddedFontData().end()))
                  .ok());
  rig->ui->SetCaptionCues({CaptionCue("مرحبا")}, 500000);
  rig->ui->Frame(0);
  EXPECT_GT(GlyphsOfFace(rig->ui->GetDrawList(), kSystemFaceId), 0U);
}
#endif

TEST_P(DesktopUiGoldenTest, CaptionPreferencesApplyOnTheNextFrame) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  testing::Playing(rig->harness);
  rig->ui->SetCaptionCues({CaptionCue("A")}, 500000);
  rig->ui->Frame(0);
  const DrawList visible = rig->ui->GetDrawList();
  penumbra::CaptionPreferences preferences;
  preferences.enabled = false;
  rig->ui->SetCaptionPreferences(preferences);
  rig->ui->Frame(0);
  EXPECT_NE(rig->ui->GetDrawList(), visible);
  preferences.enabled = true;
  rig->ui->SetCaptionPreferences(preferences);
  rig->ui->Frame(0);
  EXPECT_EQ(rig->ui->GetDrawList(), visible);
}

TEST_P(DesktopUiGoldenTest, PictureOffsetMovesVideoAndClipsItToTarget) {
  RigOptions options = Options();
  options.density = 2.0F;
  std::unique_ptr<Rig> rig = MakeRig(options);
  if (rig == nullptr) {
    return;
  }
  rig->presenter->Get().SetOverlaySource(nullptr);
  penumbra::desktop::PresentRequest request;
  request.frame = &rig->backdrop.Frame();
  rig->presenter->Window().SetPictureOffset(0);
  ASSERT_TRUE(rig->presenter->Get().Present(request).ok());
  const absl::StatusOr<RgbaImage> still = rig->presenter->ReadbackTarget();
  ASSERT_TRUE(still.ok()) << still.status();

  rig->presenter->Window().SetPictureOffset(20.0F);
  ASSERT_TRUE(rig->presenter->Get().Present(request).ok());
  const absl::StatusOr<RgbaImage> shifted = rig->presenter->ReadbackTarget();
  ASSERT_TRUE(shifted.ok()) << shifted.status();
  EXPECT_NE(Pixel(*still, 480, 10), Pixel(*shifted, 480, 10));
}

TEST_P(DesktopUiGoldenTest, PositionedCaptionsFollowThePresentedVideoRect) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  auto port = penumbra::desktop::CreatePort();
  ASSERT_TRUE(port.ok()) << port.status();
  umbra::player::PlayerOptions options;
  options.post_task = [](const std::function<void()>&,
                         std::chrono::microseconds) {};
  auto player = umbra::player::internal::PlayerAccess::CreateWithPort(
      std::move(options), std::move(*port));
  ASSERT_NE(player, nullptr);
  const auto parsed = umbra::player::AssParser::Parse(
      "[Script Info]\nPlayResX: 100\nPlayResY: 100\n"
      "[V4+ Styles]\nFormat: Name, Fontsize\nStyle: Default,4\n"
      "[Events]\nFormat: Start,End,Style,Text\n"
      "Dialogue: 0:00:00.00,0:00:10.00,Default,{\\an5\\pos(50,50)}A\n"
      "Dialogue: 0:00:00.00,0:00:10.00,Default,{\\an7\\pos(0,0)}B\n");
  ASSERT_EQ(parsed.cues.size(), 2U);
  auto track = player->AddTextTrack(umbra::player::TextTrackKind::kSubtitles,
                                    "ass", "en");
  for (const auto& cue : parsed.cues) {
    ASSERT_TRUE(track->AddCue(cue));
  }
  track->set_mode(umbra::player::TextTrackMode::kShowing);
  testing::Playing(rig->harness);
  penumbra::test::FakePort preferences_port(nullptr);
  penumbra::CaptionPreferences cached;
  const umbra::text::CaptionStyleStore styles;
  RefreshCaptionFrame(*player, preferences_port, *rig->ui, 0.5, cached, styles);
  rig->ui->Frame(0);
  const auto boxes = [&] {
    std::vector<Rect> result;
    for (const auto& command : rig->ui->GetDrawList().Commands()) {
      const auto* rect = std::get_if<RoundedRectCommand>(&command);
      if (rect != nullptr && result.size() < 2) {
        result.push_back(rect->rect);
      }
    }
    return result;
  };
  const std::vector<Rect> full = boxes();
  ASSERT_EQ(full.size(), 2U);
  EXPECT_NEAR(full[0].Centre().x, testing::kLogicalWidth / 2.0F, 0.5F);
  penumbra::ColorSpace color;
  color.matrix = 1;
  penumbra::desktop::testing::TestFrame narrow(penumbra::PixelFormat::kI420,
                                               120, 300, color);
  penumbra::desktop::PresentRequest request;
  request.frame = &narrow.Frame();
  ASSERT_TRUE(rig->presenter->Get().Present(request).ok());
  const penumbra::desktop::PixelRect video =
      rig->presenter->Window().VideoRect();
  EXPECT_EQ(video.width, 120);
  EXPECT_EQ(video.height, testing::kLogicalHeight);
  EXPECT_EQ(video.x, (testing::kLogicalWidth - 120) / 2);
  const std::vector<Rect> fitted = boxes();
  ASSERT_EQ(fitted.size(), 2U);
  EXPECT_NEAR(fitted[0].Centre().x, video.x + (video.width / 2.0F), 0.5F);
  EXPECT_NEAR(fitted[0].Centre().y, video.height / 2.0F, 0.5F);
  EXPECT_NEAR(fitted[1].x, static_cast<float>(video.x), 0.5F);
  EXPECT_NEAR(fitted[1].y, static_cast<float>(video.y), 0.5F);

  penumbra::desktop::testing::TestFrame wide(penumbra::PixelFormat::kI420, 480,
                                             120, color);
  request.frame = &wide.Frame();
  RefreshCaptionFrame(*player, preferences_port, *rig->ui, 0.5, cached, styles);
  rig->ui->Frame(0);
  ASSERT_TRUE(rig->presenter->Get().Present(request).ok());
  const auto letterboxed = boxes();
  ASSERT_EQ(letterboxed.size(), 2U);
  EXPECT_NEAR(letterboxed[1].x, 0.0F, 0.5F);
  EXPECT_NEAR(letterboxed[1].y, (testing::kLogicalHeight - 120) / 2.0F, 0.5F);

  const std::size_t with_ass = rig->ui->GetDrawList().Commands().size();
  ASSERT_FALSE(player->settings().Set("text.ass.enabled", false));
  RefreshCaptionFrame(*player, preferences_port, *rig->ui, 0.5, cached, styles);
  rig->ui->Frame(0);
  EXPECT_LT(rig->ui->GetDrawList().Commands().size(), with_ass);
  ASSERT_FALSE(player->settings().Set("text.ass.enabled", true));
  RefreshCaptionFrame(*player, preferences_port, *rig->ui, 0.5, cached, styles);
  rig->ui->Frame(0);
  EXPECT_EQ(rig->ui->GetDrawList().Commands().size(), with_ass);
}

TEST_P(DesktopUiGoldenTest, CaptionFramePollsPlatformAndPlayerSettings) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  auto port = penumbra::desktop::CreatePort();
  ASSERT_TRUE(port.ok()) << port.status();
  umbra::player::PlayerOptions options;
  options.post_task = [](const std::function<void()>&,
                         std::chrono::microseconds) {};
  auto player = umbra::player::internal::PlayerAccess::CreateWithPort(
      std::move(options), std::move(*port));
  ASSERT_NE(player, nullptr);
  auto track = player->AddTextTrack(umbra::player::TextTrackKind::kCaptions,
                                    "captions", "en");
  auto cue = CaptionCue("A");
  cue.runs.front().font_size = 22;
  ASSERT_TRUE(track->AddCue(std::move(cue)));
  track->set_mode(umbra::player::TextTrackMode::kShowing);
  testing::Playing(rig->harness);
  penumbra::test::FakePort preferences_port(nullptr);
  penumbra::CaptionPreferences platform;
  platform.font_size_scale = 2;
  platform.text_color =
      penumbra::CaptionColor{.red = 255, .green = 0, .blue = 0};
  std::thread changed([&] {
    static_cast<void>(preferences_port.SignalCaptionPreferences(platform));
  });
  changed.join();
  penumbra::CaptionPreferences cached;
  const umbra::text::CaptionStyleStore styles;
  const auto refresh = [&] {
    RefreshCaptionFrame(*player, preferences_port, *rig->ui,
                        player->current_time(), cached, styles);
    rig->ui->Frame(0);
  };
  const auto glyph = [&]() -> const GlyphCommand* {
    for (const auto& command : rig->ui->GetDrawList().Commands()) {
      const auto* value = std::get_if<GlyphCommand>(&command);
      if (value != nullptr &&
          (value->font_size == 44 || value->font_size == 22)) {
        return value;
      }
    }
    return nullptr;
  };
  refresh();
  ASSERT_NE(glyph(), nullptr);
  EXPECT_FLOAT_EQ(glyph()->font_size, 44);
  EXPECT_FLOAT_EQ(glyph()->color.red, 1);
  ASSERT_TRUE(umbra::player::internal::SettingsAccess::SetUserFromString(
                  player->settings(), "text.text_colour", "#00FF00")
                  .ok());
  refresh();
  ASSERT_NE(glyph(), nullptr);
  EXPECT_FLOAT_EQ(glyph()->color.red, 0);
  EXPECT_FLOAT_EQ(glyph()->color.green, 1);
  ASSERT_TRUE(umbra::player::internal::SettingsAccess::SetUserFromString(
                  player->settings(), "text.style_source", "settings")
                  .ok());
  refresh();
  ASSERT_NE(glyph(), nullptr);
  EXPECT_FLOAT_EQ(glyph()->font_size, 22);
  platform.enabled = false;
  ASSERT_TRUE(umbra::player::internal::SettingsAccess::SetUserFromString(
                  player->settings(), "text.style_source", "platform")
                  .ok());
  static_cast<void>(preferences_port.SignalCaptionPreferences(platform));
  refresh();
  EXPECT_EQ(glyph(), nullptr);
}

TEST_P(DesktopUiGoldenTest, CaptionLayoutSettingsReachTheCompositor) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  auto port = penumbra::desktop::CreatePort();
  ASSERT_TRUE(port.ok()) << port.status();
  umbra::player::PlayerOptions options;
  options.post_task = [](const std::function<void()>&,
                         std::chrono::microseconds) {};
  auto player = umbra::player::internal::PlayerAccess::CreateWithPort(
      std::move(options), std::move(*port));
  ASSERT_NE(player, nullptr);
  auto track = player->AddTextTrack(umbra::player::TextTrackKind::kCaptions,
                                    "captions", "en");
  auto cue = CaptionCue("A");
  ASSERT_TRUE(track->AddCue(std::move(cue)));
  track->set_mode(umbra::player::TextTrackMode::kShowing);
  testing::Playing(rig->harness);
  penumbra::test::FakePort preferences_port(nullptr);
  penumbra::CaptionPreferences cached;
  const umbra::text::CaptionStyleStore styles;
  const auto bottom = [&] {
    RefreshCaptionFrame(*player, preferences_port, *rig->ui,
                        player->current_time(), cached, styles);
    rig->ui->Frame(0);
    for (const auto& command : rig->ui->GetDrawList().Commands()) {
      if (const auto* rect = std::get_if<RoundedRectCommand>(&command)) {
        return rect->rect.Bottom();
      }
    }
    return -1.0F;
  };
  const auto set = [&](const char* key, const char* value) {
    ASSERT_TRUE(umbra::player::internal::SettingsAccess::SetUserFromString(
                    player->settings(), key, value)
                    .ok());
  };
  const float avoiding = bottom();
  ASSERT_GT(avoiding, 0.0F);
  EXPECT_LT(avoiding, testing::kLogicalHeight * 0.75F);
  set("text.layout.avoid_controls", "false");
  const float covered = bottom();
  EXPECT_FLOAT_EQ(covered, static_cast<float>(testing::kLogicalHeight));
  set("text.layout.safe_area_percent", "80");
  EXPECT_FLOAT_EQ(bottom(), testing::kLogicalHeight * 0.9F);
  set("text.layout.avoid_controls", "true");
  EXPECT_FLOAT_EQ(bottom(), avoiding);
}

TEST(DesktopUiGoldenComparisonTest, PngRoundTripsRgbPixels) {
  RgbaImage expected;
  expected.size = penumbra::desktop::PixelSize{.width = 2, .height = 1};
  expected.pixels = {12, 34, 56, 255, 78, 90, 123, 255};
  const std::optional<RgbaImage> actual =
      testing::FromPng(testing::ToPng(expected));
  ASSERT_TRUE(actual.has_value());
  EXPECT_EQ(actual->size, expected.size);
  EXPECT_EQ(actual->pixels, expected.pixels);
}

TEST(DesktopUiGoldenComparisonTest, OnePixelLayoutRegressionExceedsTolerance) {
  RgbaImage expected;
  expected.size = penumbra::desktop::PixelSize{.width = 16, .height = 16};
  expected.pixels.resize(static_cast<std::size_t>(16 * 16 * 4), 0);
  RgbaImage actual = expected;
  const auto pixel = static_cast<std::size_t>((4 * 16 + 4) * 4);
  actual.pixels.at(pixel) = 255;
  actual.pixels.at(pixel + 1) = 255;
  actual.pixels.at(pixel + 2) = 255;
  const testing::Comparison comparison = testing::Compare(actual, expected, 24);
  EXPECT_FALSE(comparison.exceeding_fraction <= kExceedingFractionLimit &&
               comparison.mean_difference <= kMeanLimit);
  EXPECT_GT(comparison.mean_difference, kMeanLimit);
}

TEST_P(DesktopUiGoldenTest, PlayingWithControls) {
  RunGolden("playing", testing::Playing);
}

TEST_P(DesktopUiGoldenTest, HdrPillAtEachViewport) {
  struct Frame {
    std::int32_t width;
    std::int32_t height;
  };
  const absl::StatusOr<DesktopTheme> theme = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.beam", .options = {}, .layout = {}});
  ASSERT_TRUE(theme.ok()) << theme.status();
  for (const Frame frame :
       {Frame{.width = 960, .height = 540}, Frame{.width = 600, .height = 338},
        Frame{.width = 400, .height = 225},
        Frame{.width = 390, .height = 693}}) {
    RigOptions options = Options();
    options.ui.theme = theme->feed;
    options.width = frame.width;
    options.height = frame.height;
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Playing(rig->harness);
    umbra::ui::TrackCatalogue tracks;
    tracks.quality = {{.id = "sdr",
                       .label = "",
                       .height = 1080,
                       .bitrate_bps = 5'000'000,
                       .width = 1920,
                       .frame_rate = 30,
                       .codec = umbra::ui::QualityCodec::kUnknown,
                       .range = umbra::ui::QualityRange::kSdr,
                       .playable = true,
                       .current = false},
                      {.id = "hdr",
                       .label = "",
                       .height = 1080,
                       .bitrate_bps = 6'000'000,
                       .width = 1920,
                       .frame_rate = 30,
                       .codec = umbra::ui::QualityCodec::kUnknown,
                       .range = umbra::ui::QualityRange::kPq,
                       .playable = true,
                       .current = true}};
    rig->harness.Send(umbra::ui::SetMenu{
        .root = umbra::ui::BuildPlayerMenu(
            tracks, "", {}, false, false, true,
            {.detailed = true, .panel = false, .quality_bars = true})});
    rig->harness.Send(umbra::ui::ShowControls{});
    const auto snapshot = rig->harness.Driver().TakeSnapshot();
    const auto hdr = std::ranges::find_if(
        snapshot->controls.controls, [](const umbra::ui::ControlView& control) {
          return control.id == umbra::ui::ControlId::kHdr;
        });
    ASSERT_NE(hdr, snapshot->controls.controls.end());
    ASSERT_TRUE(hdr->visible);
    ASSERT_TRUE(hdr->pressed.value_or(false));
    ExpectGolden("hdr_pill_" + std::to_string(frame.width) + "x" +
                     std::to_string(frame.height),
                 rig->Render());
    if (frame.width == 960) {
      tracks.quality[0].current = true;
      tracks.quality[1].current = false;
      rig->harness.Send(umbra::ui::SetMenu{
          .root = umbra::ui::BuildPlayerMenu(
              tracks, "", {}, false, false, true,
              {.detailed = true, .panel = false, .quality_bars = true})});
      const auto sdr_snapshot = rig->harness.Driver().TakeSnapshot();
      const auto sdr_hdr = std::ranges::find_if(
          sdr_snapshot->controls.controls,
          [](const umbra::ui::ControlView& control) {
            return control.id == umbra::ui::ControlId::kHdr;
          });
      ASSERT_NE(sdr_hdr, sdr_snapshot->controls.controls.end());
      EXPECT_FALSE(sdr_hdr->pressed.value_or(false));
      ExpectGolden("hdr_pill_sdr_960x540", rig->Render());
      tracks.quality[0].current = false;
      tracks.quality[1].current = true;
      rig->harness.Send(umbra::ui::SetMenu{
          .root = umbra::ui::BuildPlayerMenu(
              tracks, "", {}, false, false, true,
              {.detailed = true, .panel = false, .quality_bars = true})});
      rig->harness.Send(
          umbra::ui::FocusControl{.id = umbra::ui::ControlId::kHdr});
      ExpectGolden("hdr_pill_focus_960x540", rig->Render());
    }
  }
}

TEST_P(DesktopUiGoldenTest, Paused) { RunGolden("paused", testing::Paused); }

RigOptions WithLayout(std::string_view theme, std::string_view layout) {
  RigOptions options;
  options.config.theme_layout = testing::ExampleLayout(theme, layout);
  return options;
}

TEST_P(DesktopUiGoldenTest, TelevisionLayout) {
  RunGolden("layout_two_row_tv", testing::Playing,
            WithLayout("slate", "two_row_tv"));
}

TEST_P(DesktopUiGoldenTest, InlineLayout) {
  RigOptions options = WithLayout("thread", "inline");
  options.config.time_mode = umbra::ui::TimeMode::kSplitRemaining;
  RunGolden("layout_inline", testing::Playing, options);
}

TEST_P(DesktopUiGoldenTest, EdgeLayout) {
  RigOptions options = WithLayout("harbour", "edge");
  options.config.time_mode = umbra::ui::TimeMode::kRemaining;
  RunGolden("layout_edge", testing::Playing, options);
}

TEST_P(DesktopUiGoldenTest, HybridLayout) {
  RunGolden("layout_hybrid", testing::Playing, WithLayout("harbour", "hybrid"));
}

TEST_P(DesktopUiGoldenTest, Buffering) {
  RunGolden("buffering", testing::Buffering);
}

TEST_P(DesktopUiGoldenTest, Error) { RunGolden("error", testing::Failed); }

TEST_P(DesktopUiGoldenTest, Notice) { RunGolden("notice", testing::Noticed); }

TEST_P(DesktopUiGoldenTest, ControlsHidden) {
  RunGolden("hidden", testing::ControlsHidden);
}

TEST_P(DesktopUiGoldenTest, FocusRing) { RunGolden("focus", testing::Focused); }

TEST_P(DesktopUiGoldenTest, LiveBadgeAtTheEdge) {
  RunGolden("live_at_edge", testing::LiveAtEdge);
}

TEST_P(DesktopUiGoldenTest, LiveBadgeBehindTheEdge) {
  RunGolden("live_behind", testing::LiveBehind);
}

TEST_P(DesktopUiGoldenTest, LiveBadgeFocusedBehindTheEdge) {
  RunGolden("live_behind_focused", testing::LiveBehindFocused);
}

TEST_P(DesktopUiGoldenTest, AdBandWithLearnMoreFocused) {
  RunGolden("ad_learn_more_focused", testing::AdLearnMoreFocused);
}

TEST_P(DesktopUiGoldenTest, CompactAdBandWhileWaiting) {
  RigOptions options = Options();
  options.width = 479;
  options.height = 270;
  RunGolden(
      "ad_waiting_width_479",
      [](testing::DriverHarness& harness) {
        harness.Prepare(true);
        harness.Send(
            umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                      .skippable = true,
                                      .countdown_seconds = 2,
                                      .pod_index = 1,
                                      .pod_size = 2,
                                      .click_through = true});
        harness.Send(umbra::ui::AdPlaybackStarted{});
      },
      options);
}

TEST_P(DesktopUiGoldenTest, MinimalAdBandWithSkipAvailable) {
  RigOptions options = Options();
  options.width = 239;
  options.height = 135;
  RunGolden(
      "ad_skippable_width_239",
      [](testing::DriverHarness& harness) {
        harness.Prepare(true);
        harness.Send(
            umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                      .skippable = true,
                                      .pod_index = 1,
                                      .pod_size = 2,
                                      .click_through = true});
        harness.Send(umbra::ui::AdPlaybackStarted{});
        harness.Send(umbra::ui::AdSkipAvailable{});
      },
      options);
}

TEST_P(DesktopUiGoldenTest, SettingsMenu) {
  RunGolden("menu", testing::MenuOpened);
}

TEST_P(DesktopUiGoldenTest, SettingsSubmenuScrollsToTheHighlightedRow) {
  RunGolden("menu_quality", testing::MenuQuality);
}

void ResponsivePlayback(testing::DriverHarness& harness) {
  constexpr std::int64_t kDuration = 54'800'000;
  testing::Paused(harness);
  harness.Send(
      umbra::ui::DurationChanged{.duration_us = kDuration, .live = false});
  harness.Send(umbra::ui::SeekableChanged{.start_us = 0, .end_us = kDuration});
  harness.Send(umbra::ui::BufferedChanged{.ranges = {}});
  harness.Send(umbra::ui::TimeUpdate{.position_us = 20'276'000,
                                     .anchor_us = harness.NowMicros()});
  harness.Player().tracks = {
      .audio =
          {{.id = "music", .label = "Music", .language = "", .selected = true},
           {.id = "audio",
            .label = "Dialogue",
            .language = "en",
            .selected = false}},
      .quality = {{.id = "1440",
                   .label = "1440p",
                   .height = 1440,
                   .bitrate_bps = 8'000'000}},
      .text = {{.id = "en",
                .label = "English",
                .language = "en",
                .kind = umbra::ui::TextOptionKind::kSubtitles,
                .showing = false}},
      .rate = 1,
      .chapters = {}};
  harness.Player().Emit(umbra::ui::PlayerSignal::kTracksChanged);
  harness.Send(umbra::ui::PresentationAvailabilityChanged{
      .mode = umbra::ui::PresentationMode::kPictureInPicture,
      .available = true});
}

TEST_P(DesktopUiGoldenTest, ResponsiveControls) {
  for (const int width : {239, 240, 339, 340, 479, 480, 619, 620}) {
    SCOPED_TRACE(width);
    RigOptions options = Options();
    options.width = width;
    options.height = ((width * 9 + 15) / 16) + 1;
    RunGolden("controls_width_" + std::to_string(width), ResponsivePlayback,
              options);
  }
}

TEST_P(DesktopUiGoldenTest, ResponsiveSettings) {
  for (const int width : {479, 480}) {
    SCOPED_TRACE(width);
    RigOptions options = Options();
    options.width = width;
    options.height = ((width * 9 + 15) / 16) + 1;
    RunGolden(
        "settings_width_" + std::to_string(width),
        [](testing::DriverHarness& harness) {
          ResponsivePlayback(harness);
          harness.Send(umbra::ui::OpenMenu{});
        },
        options);
  }
}

TEST_P(DesktopUiGoldenTest, MirroredSettingsMenu) {
  RigOptions options;
  options.ui.locale = Locale::kPseudoMirrored;
  options.config.rtl = true;
  options.config.mirror_control_bar = false;
  RunGolden("menu_mirrored", testing::MenuOpened, options);
}

TEST_P(DesktopUiGoldenTest, HighContrast) {
  RigOptions options;
  options.ui.contexts.high_contrast = true;
  RunGolden("high_contrast", testing::Focused, options);
}

TEST_P(DesktopUiGoldenTest, PseudoAccentedError) {
  RigOptions options;
  options.ui.locale = Locale::kPseudoAccented;
  RunGolden("error_accented", testing::Failed, options);
}

TEST_P(DesktopUiGoldenTest, PseudoMirroredError) {
  RigOptions options;
  options.ui.locale = Locale::kPseudoMirrored;
  options.config.rtl = true;
  options.config.mirror_control_bar = false;
  RunGolden("error_mirrored", testing::Failed, options);
}

TEST_P(DesktopUiGoldenTest, TokenOverrideChangesTheImageWithoutCodeChanges) {
  std::unique_ptr<Rig> base = MakeRig(Options());
  if (base == nullptr) {
    return;
  }
  testing::Playing(base->harness);
  const RgbaImage before = base->Render();
  RigOptions options;
  umbra::theme::Selection selection;
  selection.token_overrides["player.seekbar.played"] = R"("#ff8000")";
  options.ui.theme = testing::LoadedTheme(selection);
  std::unique_ptr<Rig> changed = MakeRig(options);
  ASSERT_NE(changed, nullptr);
  testing::Playing(changed->harness);
  const RgbaImage after = changed->Render();
  changed->ui->Frame(changed->harness.NowMicros());
  const ControlLayout* seek =
      changed->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  const int x = static_cast<int>(seek->track.x + (seek->track.width / 10));
  const int y = static_cast<int>(seek->track.Centre().y);
  EXPECT_NE(Pixel(before, x, y), Pixel(after, x, y));
  const std::vector<std::uint8_t> pixel = Pixel(after, x, y);
  EXPECT_NEAR(pixel.at(0), Channel(1.0), 2);
  EXPECT_NEAR(pixel.at(1), Channel(0.5), 2);
  EXPECT_NEAR(pixel.at(2), Channel(0.0), 2);
}

TEST_P(DesktopUiGoldenTest, DrawsThePaletteOfTheGamutTheTargetOffers) {
  using penumbra::desktop::OverlayGamut;
  RigOptions options;
  options.display_gamut = OverlayGamut::kDisplayP3;
  umbra::theme::Selection selection;
  selection.token_overrides["player.seekbar.played"] =
      R"({"colorSpace":"display-p3","components":[1,0.5,0]})";
  options.ui.theme = testing::LoadedTheme(selection);
  std::unique_ptr<Rig> rig = MakeRig(options);
  if (rig == nullptr) {
    return;
  }
  testing::Playing(rig->harness);
  EXPECT_EQ(rig->ui->ThemePalette(), umbra::theme::Palette::kSrgb);
  const Rgba mapped = rig->ui->CurrentStyle().played;
  rig->ui->Frame(rig->harness.NowMicros());
  penumbra::desktop::PresentRequest request;
  request.frame = &rig->backdrop.Frame();
  ASSERT_TRUE(rig->presenter->Get().Present(request).ok());
  const ControlLayout* seek =
      rig->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  const int x = static_cast<int>(seek->track.x + (seek->track.width / 10));
  const int y = static_cast<int>(seek->track.Centre().y);
  const OverlayGamut offered =
      rig->presenter->Get().Capabilities().overlay_gamut;
  if (offered == OverlayGamut::kSrgb) {
    EXPECT_EQ(rig->ui->ThemePalette(), umbra::theme::Palette::kSrgb);
    EXPECT_EQ(rig->ui->CurrentStyle().played, mapped);
    const absl::StatusOr<RgbaImage> image = rig->presenter->ReadbackTarget();
    ASSERT_TRUE(image.ok()) << image.status();
    const std::vector<std::uint8_t> pixel = Pixel(*image, x, y);
    EXPECT_NEAR(pixel.at(0), Channel(mapped.red), 2);
    EXPECT_NEAR(pixel.at(1), Channel(mapped.green), 2);
    EXPECT_NEAR(pixel.at(2), Channel(mapped.blue), 2);
    return;
  }
  ASSERT_EQ(offered, OverlayGamut::kDisplayP3);
  EXPECT_EQ(rig->ui->ThemePalette(), umbra::theme::Palette::kDisplayP3);
  const umbra::theme::Rgba expected = umbra::theme::ToExtendedSrgb(
      umbra::theme::Rgba{.red = 1, .green = 0.5, .blue = 0, .alpha = 1},
      umbra::theme::Palette::kDisplayP3);
  const Rgba played = rig->ui->CurrentStyle().played;
  EXPECT_NEAR(played.red, expected.red, 1e-4);
  EXPECT_NEAR(played.blue, expected.blue, 1e-4);
  const absl::StatusOr<penumbra::desktop::testing::ExtendedPixels> image =
      rig->presenter->ReadbackExtendedTarget();
  ASSERT_TRUE(image.ok()) << image.status();
  const std::size_t offset = ((static_cast<std::size_t>(y) *
                               static_cast<std::size_t>(image->size.width)) +
                              static_cast<std::size_t>(x)) *
                             4;
  constexpr double kTolerance = 2.0 / 510.0;
  EXPECT_NEAR(image->rgba.at(offset), expected.red, kTolerance);
  EXPECT_NEAR(image->rgba.at(offset + 1), expected.green, kTolerance);
  EXPECT_NEAR(image->rgba.at(offset + 2), expected.blue, kTolerance);
  EXPECT_GT(image->rgba.at(offset), 1.0F);
  EXPECT_LT(image->rgba.at(offset + 2), 0.0F);
  ASSERT_TRUE(
      rig->ui->SetTheme(testing::LoadedTheme(selection), rig->ui->Contexts())
          .ok());
  EXPECT_EQ(rig->ui->ThemePalette(), umbra::theme::Palette::kDisplayP3);
  const Rgba switched = rig->ui->CurrentStyle().played;
  EXPECT_NEAR(switched.red, expected.red, 1e-4);
  EXPECT_NEAR(switched.blue, expected.blue, 1e-4);
}

TEST_P(DesktopUiGoldenTest, ReducedMotionKeepsTheSpinnerStill) {
  RigOptions options;
  options.ui.contexts.reduced_motion = true;
  std::unique_ptr<Rig> rig = MakeRig(options);
  if (rig == nullptr) {
    return;
  }
  testing::Buffering(rig->harness);
  const RgbaImage first = rig->Render();
  rig->harness.AdvanceMillis(137);
  const RgbaImage second = rig->Render();
  EXPECT_EQ(first.pixels, second.pixels);
}

TEST_P(DesktopUiGoldenTest, FullMotionAnimatesTheSpinner) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  testing::Buffering(rig->harness);
  const RgbaImage first = rig->Render();
  rig->harness.AdvanceMillis(137);
  const RgbaImage second = rig->Render();
  EXPECT_NE(first.pixels, second.pixels);
}

TEST_P(DesktopUiGoldenTest, HiDpiScalesTheLayoutNotTheLogicalSize) {
  RigOptions options;
  options.density = 2.0F;
  std::unique_ptr<Rig> sharp = MakeRig(options);
  std::unique_ptr<Rig> plain = MakeRig(Options());
  if (sharp == nullptr || plain == nullptr) {
    return;
  }
  testing::Paused(sharp->harness);
  testing::Paused(plain->harness);
  const RgbaImage big = sharp->Render();
  const RgbaImage small = plain->Render();
  EXPECT_EQ(big.size.width, 2 * small.size.width);
  EXPECT_EQ(big.size.height, 2 * small.size.height);
  const ControlLayout* a =
      sharp->ui->GetLayout().Find(umbra::ui::ControlId::kPlayPause);
  const ControlLayout* b =
      plain->ui->GetLayout().Find(umbra::ui::ControlId::kPlayPause);
  ASSERT_NE(a, nullptr);
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(a->hit, b->hit);
  const int corner_x = static_cast<int>(a->hit.x) + 4;
  const int corner_y = static_cast<int>(a->hit.Centre().y);
  const std::vector<std::uint8_t> small_pixel =
      Pixel(small, corner_x, corner_y);
  const std::vector<std::uint8_t> big_pixel =
      Pixel(big, 2 * corner_x, 2 * corner_y);
  for (std::size_t channel = 0; channel < 3; ++channel) {
    EXPECT_NEAR(small_pixel.at(channel), big_pixel.at(channel), 3);
  }
}

TEST_P(DesktopUiGoldenTest, HiDpiKeepsAdBandGeometryInLogicalUnits) {
  RigOptions options;
  options.density = 2.0F;
  std::unique_ptr<Rig> sharp = MakeRig(options);
  std::unique_ptr<Rig> plain = MakeRig(Options());
  if (sharp == nullptr || plain == nullptr) {
    return;
  }
  const auto start_ad = [](testing::DriverHarness& harness) {
    testing::Playing(harness);
    harness.Send(
        umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                  .skippable = true,
                                  .countdown_seconds = 7,
                                  .pod_index = 1,
                                  .pod_size = 3});
  };
  start_ad(sharp->harness);
  start_ad(plain->harness);
  const RgbaImage high_density = sharp->Render();
  const RgbaImage standard_density = plain->Render();
  EXPECT_EQ(high_density.size.width, 2 * standard_density.size.width);
  EXPECT_EQ(high_density.size.height, 2 * standard_density.size.height);
  const Layout& high_layout = sharp->ui->GetLayout();
  const Layout& standard_layout = plain->ui->GetLayout();
  EXPECT_EQ(high_layout.band, standard_layout.band);
  EXPECT_EQ(high_layout.provider_reserved, standard_layout.provider_reserved);
  ASSERT_TRUE(high_layout.ad_position.has_value());
  ASSERT_TRUE(standard_layout.ad_position.has_value());
  EXPECT_EQ(high_layout.ad_position->text, standard_layout.ad_position->text);
  EXPECT_EQ(high_layout.ad_position->origin,
            standard_layout.ad_position->origin);
  ASSERT_TRUE(high_layout.ad_countdown.has_value());
  ASSERT_TRUE(standard_layout.ad_countdown.has_value());
  EXPECT_EQ(high_layout.ad_countdown->origin,
            standard_layout.ad_countdown->origin);
}

std::uint32_t GlyphOf(char letter) {
  static const std::unique_ptr<TextShaper> shaper =
      *TextShaper::Create(EmbeddedFontData());
  return shaper->Shape(std::string(1, letter), TextDirection::kLeftToRight)
      .glyphs.front()
      .glyph;
}

DrawList LetterList(char letter, float size) {
  DrawList list;
  list.DrawGlyph(GlyphOf(letter), Point{10.0F, 60.0F}, size,
                 Rgba{1.0F, 1.0F, 1.0F, 1.0F});
  return list;
}

int LargestDifference(const RgbaImage& first, const RgbaImage& second) {
  int largest = 0;
  if (first.pixels.size() != second.pixels.size()) {
    return 255;
  }
  for (std::size_t index = 0; index < first.pixels.size(); ++index) {
    largest =
        std::max(largest, std::abs(static_cast<int>(first.pixels[index]) -
                                   static_cast<int>(second.pixels[index])));
  }
  return largest;
}

bool HasInk(const RgbaImage& image) {
  for (std::size_t index = 0; index + 2 < image.pixels.size(); index += 4) {
    if (image.pixels[index] > 32) {
      return true;
    }
  }
  return false;
}

TEST_P(DesktopUiGoldenTest, ShowsCorrectGlyphsAfterTheAtlasResets) {
  penumbra::desktop::testing::OffscreenOptions options;
  options.logical_size =
      penumbra::desktop::PixelSize{.width = 160, .height = 80};
  std::unique_ptr<penumbra::desktop::testing::OffscreenPresenter> presenter =
      CreatePresenter(options);
  std::unique_ptr<penumbra::desktop::testing::OffscreenPresenter> reference =
      CreatePresenter(options);
  if (presenter == nullptr || reference == nullptr) {
    return;
  }
  const std::shared_ptr<const FontFace> face =
      *FontFace::Create(EmbeddedFontData());
  const std::int64_t baseline = presenter->LiveObjects()();
  const std::function<std::int64_t()> live = presenter->LiveObjects();
  const std::function<std::int64_t()> reference_live = reference->LiveObjects();
  {
    const std::shared_ptr<UiOverlayBuilder> small =
        *UiOverlayBuilder::Create(face, 32);
    const std::shared_ptr<UiOverlayBuilder> large =
        *UiOverlayBuilder::Create(face, 256);
    presenter->Get().SetOverlaySource(small);
    reference->Get().SetOverlaySource(large);
    const auto render =
        [](penumbra::desktop::testing::OffscreenPresenter& target,
           UiOverlayBuilder& builder, char letter, float size) {
          builder.SetDrawList(LetterList(letter, size));
          EXPECT_TRUE(
              target.Get().Present(penumbra::desktop::PresentRequest{}).ok());
          absl::StatusOr<RgbaImage> image = target.ReadbackTarget();
          EXPECT_TRUE(image.ok());
          return image.ok() ? *std::move(image) : RgbaImage{};
        };
    const RgbaImage first = render(*presenter, *small, 'H', 20.0F);
    EXPECT_TRUE(HasInk(first));
    EXPECT_LE(LargestDifference(first, render(*reference, *large, 'H', 20.0F)),
              2);
    const RgbaImage reset = render(*presenter, *small, 'W', 28.0F);
    EXPECT_TRUE(HasInk(reset));
    EXPECT_GT(LargestDifference(first, reset), 32);
    EXPECT_LE(LargestDifference(reset, render(*reference, *large, 'W', 28.0F)),
              2);
    const RgbaImage partial = render(*presenter, *small, 'H', 20.0F);
    EXPECT_LE(LargestDifference(first, partial), 2);
    EXPECT_GT(small->VertexCount(), 0U);
    presenter->Get().SetOverlaySource(nullptr);
    reference->Get().SetOverlaySource(nullptr);
  }
  EXPECT_EQ(presenter->LiveObjects()(), baseline);
  EXPECT_EQ(reference->LiveObjects()(), baseline);
  presenter.reset();
  reference.reset();
  EXPECT_EQ(live(), 0);
  EXPECT_EQ(reference_live(), 0);
}

DrawList IconGrid() {
  constexpr int kColumns = 6;
  constexpr float kCell = 32.0F;
  constexpr float kGap = 8.0F;
  DrawList list;
  for (std::size_t index = 0; index < kIconCount; ++index) {
    const std::size_t row_index = index / kColumns;
    const auto column = static_cast<float>(index % kColumns);
    const auto row = static_cast<float>(row_index);
    list.DrawIcon(Rect{kGap + (column * (kCell + kGap)),
                       kGap + (row * (kCell + kGap)), kCell, kCell},
                  static_cast<IconId>(index), Rgba{1.0F, 1.0F, 1.0F, 1.0F});
  }
  return list;
}

void ExpectIconGolden(
    const std::string& name, float density,
    std::unique_ptr<penumbra::desktop::testing::OffscreenPresenter> presenter) {
  if (presenter == nullptr) {
    return;
  }
  const std::shared_ptr<const FontFace> face =
      *FontFace::Create(EmbeddedFontData());
  const std::shared_ptr<UiOverlayBuilder> builder =
      *UiOverlayBuilder::Create(face, 64);
  presenter->Get().SetOverlaySource(builder);
  builder->SetDrawList(IconGrid());
  ASSERT_TRUE(
      presenter->Get().Present(penumbra::desktop::PresentRequest{}).ok());
  absl::StatusOr<RgbaImage> image = presenter->ReadbackTarget();
  ASSERT_TRUE(image.ok());
  EXPECT_TRUE(HasInk(*image));
  EXPECT_EQ(image->size.width, static_cast<int>(240.0F * density));
  ExpectGolden(name, *image);
  presenter->Get().SetOverlaySource(nullptr);
}

TEST_P(DesktopUiGoldenTest, DrawsEveryDefaultIconFromTheCoverageAtlasAt1x) {
  penumbra::desktop::testing::OffscreenOptions options;
  options.logical_size =
      penumbra::desktop::PixelSize{.width = 240, .height = 128};
  options.pixel_density = 1.0F;
  ExpectIconGolden("icons_1x", 1.0F, CreatePresenter(options));
}

TEST_P(DesktopUiGoldenTest, DrawsEveryDefaultIconFromTheCoverageAtlasAt2x) {
  penumbra::desktop::testing::OffscreenOptions options;
  options.logical_size =
      penumbra::desktop::PixelSize{.width = 240, .height = 128};
  options.pixel_density = 2.0F;
  ExpectIconGolden("icons_2x", 2.0F, CreatePresenter(options));
}

TEST_P(DesktopUiGoldenTest, DrawsEveryDefaultIconFromTheCoverageAtlasAt3x) {
  penumbra::desktop::testing::OffscreenOptions options;
  options.logical_size =
      penumbra::desktop::PixelSize{.width = 240, .height = 128};
  options.pixel_density = 3.0F;
  ExpectIconGolden("icons_3x", 3.0F, CreatePresenter(options));
}

TEST_P(DesktopUiGoldenTest, DrawsAClippedDashedGradientStrokeFromTheAtlas) {
  penumbra::desktop::testing::OffscreenOptions options;
  options.logical_size =
      penumbra::desktop::PixelSize{.width = 48, .height = 48};
  options.pixel_density = 2.0F;
  auto presenter = CreatePresenter(options);
  if (presenter == nullptr) {
    return;
  }

  const auto icon = umbra::theme::ReadSvgIcon(R"svg(
<svg viewBox="0 0 24 24">
  <defs>
    <clipPath id="clip"><path d="M 0 0 L 24 0 L 24 15 L 0 15 Z"/></clipPath>
    <linearGradient id="fade" gradientUnits="userSpaceOnUse"
                    x1="2" y1="0" x2="22" y2="0">
      <stop offset="0" stop-opacity="0.15"/>
      <stop offset="1" stop-opacity="1"/>
    </linearGradient>
  </defs>
  <g clip-path="url(#clip)">
    <path d="M 2 13 C 2 7 7 4 12 4 C 17 4 22 7 22 13
             C 22 19 17 22 12 22 C 7 22 2 19 2 13 Z"
          fill="none" stroke="url(#fade)" stroke-width="3"
          stroke-dasharray="4 2"/>
  </g>
</svg>)svg");
  ASSERT_TRUE(icon.ok()) << icon.status();
  const auto defaults = DefaultIconSet();
  ASSERT_TRUE(defaults.ok()) << defaults.status();
  IconSet icons = **defaults;
  icons.insert_or_assign("play", *icon);

  auto face = FontFace::Create(EmbeddedFontData());
  ASSERT_TRUE(face.ok()) << face.status();
  const auto builder = UiOverlayBuilder::Create(*std::move(face), 64);
  ASSERT_TRUE(builder.ok()) << builder.status();
  ASSERT_TRUE((*builder)->SetIcons(std::move(icons)).ok());
  DrawList list;
  list.DrawIcon(Rect{4.0F, 4.0F, 40.0F, 40.0F}, IconId::kPlay,
                Rgba{1.0F, 1.0F, 1.0F, 1.0F});
  (*builder)->SetDrawList(list);
  presenter->Get().SetOverlaySource(*builder);
  ASSERT_TRUE(
      presenter->Get().Present(penumbra::desktop::PresentRequest{}).ok());
  const auto image = presenter->ReadbackTarget();
  presenter->Get().SetOverlaySource(nullptr);
  ASSERT_TRUE(image.ok()) << image.status();
  ASSERT_TRUE(HasInk(*image));
  ExpectGolden("icon_clipped_dashed_gradient", *image);
}

TEST_P(DesktopUiGoldenTest, ReleasesEveryGpuResource) {
  std::unique_ptr<Rig> rig = MakeRig(Options());
  if (rig == nullptr) {
    return;
  }
  testing::Failed(rig->harness);
  static_cast<void>(rig->Render());
  const std::int64_t with_ui = rig->presenter->LiveObjects()();
  rig->ui.reset();
  const std::int64_t without_ui = rig->presenter->LiveObjects()();
  EXPECT_LT(without_ui, with_ui);
  for (int round = 0; round < 3; ++round) {
    absl::StatusOr<std::unique_ptr<DesktopUi>> ui = DesktopUi::Create(
        rig->presenter->Window(), rig->harness.Driver(), DesktopUiOptions{});
    ASSERT_TRUE(ui.ok());
    rig->ui = *std::move(ui);
    static_cast<void>(rig->Render());
    EXPECT_EQ(rig->presenter->LiveObjects()(), with_ui);
    rig->ui.reset();
    EXPECT_EQ(rig->presenter->LiveObjects()(), without_ui);
  }
}

SDL_Event MouseButton(SDL_EventType type, float x, float y) {
  SDL_MouseButtonEvent button{};
  button.type = type;
  button.button = SDL_BUTTON_LEFT;
  button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
  button.clicks = 1;
  button.x = x;
  button.y = y;
  SDL_Event event{};
  std::memcpy(&event, &button, sizeof(button));
  return event;
}

SDL_Event MouseMotion(float x, float y, SDL_MouseButtonFlags held = 0) {
  SDL_MouseMotionEvent motion{};
  motion.type = SDL_EVENT_MOUSE_MOTION;
  motion.x = x;
  motion.y = y;
  motion.state = held;
  SDL_Event event{};
  std::memcpy(&event, &motion, sizeof(motion));
  return event;
}

SDL_Event Key(SDL_Keycode key, SDL_Keymod modifiers = SDL_KMOD_NONE) {
  SDL_KeyboardEvent press{};
  press.type = SDL_EVENT_KEY_DOWN;
  press.key = key;
  press.mod = modifiers;
  press.down = true;
  SDL_Event event{};
  std::memcpy(&event, &press, sizeof(press));
  return event;
}

struct SeekCall {
  bool precise = false;
  std::int64_t position_us = 0;
};

std::size_t CountCalls(const std::vector<std::string>& calls,
                       const std::string& name) {
  return static_cast<std::size_t>(std::ranges::count(calls, name));
}

std::vector<SeekCall> Seeks(const std::vector<std::string>& calls) {
  std::vector<SeekCall> seeks;
  for (const std::string& call : calls) {
    if (call.starts_with("seek:")) {
      seeks.push_back(
          {.precise = true, .position_us = std::stoll(call.substr(5))});
    } else if (call.starts_with("fast_seek:")) {
      seeks.push_back(
          {.precise = false, .position_us = std::stoll(call.substr(10))});
    }
  }
  return seeks;
}

std::vector<double> Volumes(const std::vector<std::string>& calls) {
  std::vector<double> volumes;
  for (const std::string& call : calls) {
    if (call.starts_with("volume:")) {
      volumes.push_back(std::stod(call.substr(7)));
    }
  }
  return volumes;
}

class DesktopUiInputTest : public UiGpuTest {
 protected:
  void SetUpRig(const RigOptions& options = Options()) {
    rig_ = MakeRig(options);
    if (rig_ == nullptr) {
      return;
    }
    testing::Playing(rig_->harness);
    static_cast<void>(rig_->Render());
    rig_->harness.Player().calls.clear();
    DrainHostEffects();
  }

  void CheckVolumePopup(std::int32_t width, std::int32_t height, bool vertical,
                        const std::string& golden) {
    RigOptions options = Options();
    options.width = width;
    options.height = height;
    if (vertical) {
      options.config.volume_direction = umbra::ui::VolumeDirection::kUpwards;
    } else {
      auto theme = std::make_shared<umbra::theme::ThemeLayout>(
          *testing::DefaultTheme().layout);
      auto& leading = theme->slots.at(0).controls;
      auto& trailing = theme->slots.at(1).controls;
      std::erase(leading, "mute");
      trailing.insert(trailing.begin(), "mute");
      options.config.theme_layout = std::move(theme);
    }
    SetUpRig(options);
    if (rig_ == nullptr) {
      return;
    }
    Send(Key(SDLK_UP));
    const ControlLayout* mute =
        rig_->ui->GetLayout().Find(umbra::ui::ControlId::kMute);
    ASSERT_NE(mute, nullptr);
    const Point point = mute->hit.Centre();
    Send(MouseMotion(point.x, point.y));
    const ControlLayout* popup =
        rig_->ui->GetLayout().Find(umbra::ui::ControlId::kVolume);
    ASSERT_NE(popup, nullptr);
    ASSERT_EQ(popup->vertical, vertical);
    static_cast<void>(rig_->Render());
    rig_->harness.AdvanceMillis(170);
    ExpectGolden(golden, rig_->Render());
  }

  std::vector<std::string>& Calls() { return rig_->harness.Player().calls; }

  void DrainHostEffects() {
    umbra::ui::UiDriver& driver = rig_->harness.Driver();
    while (const umbra::ui::SequencedEffect* queued = driver.PeekHostEffect()) {
      host_effects_.push_back(queued->effect);
      driver.PopHostEffect();
    }
  }

  std::vector<umbra::ui::PresentationMode> PresentationRequests() {
    DrainHostEffects();
    std::vector<umbra::ui::PresentationMode> modes;
    for (const umbra::ui::Effect& effect : host_effects_) {
      if (const auto* request =
              std::get_if<umbra::ui::RequestPresentation>(&effect)) {
        modes.push_back(request->mode);
      }
    }
    return modes;
  }

  auto SkipRequests() {
    DrainHostEffects();
    return std::ranges::count_if(
        host_effects_, [](const umbra::ui::Effect& effect) {
          return std::holds_alternative<umbra::ui::SkipAdRequested>(effect);
        });
  }

  std::optional<umbra::ui::ControlId> FocusTarget() {
    const auto* focused = std::get_if<umbra::ui::focus::On>(
        &rig_->harness.Driver().State().focus);
    return focused == nullptr ? std::nullopt : std::optional(focused->target);
  }

  auto ClickThroughRequests() {
    DrainHostEffects();
    return std::ranges::count_if(
        host_effects_, [](const umbra::ui::Effect& effect) {
          return std::holds_alternative<umbra::ui::AdClickThroughRequested>(
              effect);
        });
  }

  void ExpectLearnMoreClickThrough(std::int32_t width, bool has_label);

  void Send(SDL_Event event, bool seek_on_horizontal_scroll = false) {
    SDL_PushEvent(&event);
    SDL_Event polled{};
    while (SDL_PollEvent(&polled)) {
      rig_->ui->HandleEvent(polled, {}, seek_on_horizontal_scroll);
    }
  }

  std::unique_ptr<Rig> rig_;
  std::vector<umbra::ui::Effect> host_effects_;
};

TEST_P(DesktopUiInputTest, MouseClickOnPlayPauseSendsPause) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  const ControlLayout* control =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kPlayPause);
  ASSERT_NE(control, nullptr);
  const Point centre = control->hit.Centre();
  Send(MouseMotion(centre.x, centre.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, centre.x, centre.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, centre.x, centre.y));
  EXPECT_EQ(CountCalls(Calls(), "pause"), 1U);
}

TEST_P(DesktopUiInputTest, ReplayFocusFollowsTheAvailableCentreSpace) {
  using umbra::ui::ControlId;
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Send(umbra::ui::PlaybackEnded{});
  rig_->ui->Frame();
  ASSERT_NE(rig_->ui->GetLayout().Find(ControlId::kReplayCentre), nullptr);
  rig_->harness.Send(umbra::ui::FocusControl{.id = ControlId::kSeekBar});
  Send(Key(SDLK_UP));
  ASSERT_EQ(FocusTarget(), ControlId::kReplayCentre);

  ASSERT_TRUE(
      rig_->presenter->ResizeOffscreen({.width = 480, .height = 104}, 1.0F)
          .ok());
  rig_->ui->Frame();
  EXPECT_EQ(rig_->ui->GetLayout().Find(ControlId::kReplayCentre), nullptr);
  ASSERT_NE(rig_->ui->GetLayout().Find(ControlId::kPlayPause), nullptr);
  EXPECT_EQ(FocusTarget(), ControlId::kPlayPause);

  rig_->harness.Send(umbra::ui::FocusControl{.id = ControlId::kSeekBar});
  Send(Key(SDLK_UP));
  EXPECT_EQ(FocusTarget(), ControlId::kSeekBar);
  Send(Key(SDLK_RETURN));
  EXPECT_EQ(CountCalls(Calls(), "play"), 0U);

  ASSERT_TRUE(
      rig_->presenter->ResizeOffscreen({.width = 480, .height = 300}, 1.0F)
          .ok());
  rig_->ui->Frame();
  ASSERT_NE(rig_->ui->GetLayout().Find(ControlId::kReplayCentre), nullptr);
  Send(Key(SDLK_UP));
  EXPECT_EQ(FocusTarget(), ControlId::kReplayCentre);

  ASSERT_TRUE(
      rig_->presenter->ResizeOffscreen({.width = 480, .height = 104}, 1.0F)
          .ok());
  rig_->ui->Frame();
  ASSERT_EQ(FocusTarget(), ControlId::kPlayPause);
  Send(Key(SDLK_RETURN));
  EXPECT_EQ(CountCalls(Calls(), "play"), 1U);
}

TEST_P(DesktopUiInputTest, MouseClickOnTheLiveBadgeSeeksToLive) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Send(
      umbra::ui::DurationChanged{.duration_us = 0, .live = true});
  rig_->harness.Send(
      umbra::ui::SeekableChanged{.start_us = 0, .end_us = 600'000'000});
  rig_->harness.Send(umbra::ui::LiveEdgeChanged{.at_live_edge = false});
  static_cast<void>(rig_->Render());
  const ControlLayout* live =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kLive);
  ASSERT_NE(live, nullptr);
  ASSERT_TRUE(live->label.has_value());
  const Point centre = live->hit.Centre();
  Send(MouseMotion(centre.x, centre.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, centre.x, centre.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, centre.x, centre.y));
  EXPECT_EQ(CountCalls(Calls(), "seek_to_live"), 1U);
}

TEST_P(DesktopUiInputTest, KeyboardAndTouchActivateTheLiveBadge) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  testing::LiveBehindFocused(rig_->harness);
  static_cast<void>(rig_->Render());
  Send(Key(SDLK_RETURN));
  EXPECT_EQ(CountCalls(Calls(), "seek_to_live"), 1U);

  const Layout& layout = rig_->ui->GetLayout();
  const ControlLayout* live = layout.Find(umbra::ui::ControlId::kLive);
  ASSERT_NE(live, nullptr);
  const Point point = live->hit.Centre();
  const Size viewport = layout.viewport;
  SDL_Event press = MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, point.x, point.y);
  press.button.which = SDL_TOUCH_MOUSEID;
  Send(press);
  press.type = SDL_EVENT_MOUSE_BUTTON_UP;
  press.button.down = false;
  Send(press);
  SDL_Event release{};
  release.type = SDL_EVENT_FINGER_UP;
  release.tfinger.x = point.x / viewport.width;
  release.tfinger.y = point.y / viewport.height;
  Send(release);
  EXPECT_EQ(CountCalls(Calls(), "seek_to_live"), 2U);
}

TEST_P(DesktopUiInputTest, RemembersTheLastInput) {
  using umbra::ui::InputKind;
  RigOptions options = Options();
  options.config.layout = umbra::ui::Layout::kTv;
  SetUpRig(options);
  if (rig_ == nullptr) {
    return;
  }
  const auto input = [this] { return rig_->harness.Driver().State().input; };
  EXPECT_EQ(input(), std::nullopt);
  Send(MouseMotion(20, 20));
  EXPECT_EQ(input(), InputKind::kPointer);
  SDL_Event press = MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, 20, 20);
  press.button.which = SDL_TOUCH_MOUSEID;
  Send(press);
  EXPECT_EQ(input(), InputKind::kTouch);
  Send(Key(SDLK_RIGHT));
  EXPECT_EQ(input(), InputKind::kRemote);
}

TEST_P(DesktopUiInputTest, MouseRequestsSkipOnlyAfterItBecomesAvailable) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Send(umbra::ui::AdBreakStarted{.skippable = true});
  static_cast<void>(rig_->Render());
  const ControlLayout* skip =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSkipAd);
  ASSERT_NE(skip, nullptr);
  const Point locked = skip->hit.Centre();
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, locked.x, locked.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, locked.x, locked.y));
  EXPECT_EQ(SkipRequests(), 0);

  rig_->harness.Send(umbra::ui::AdSkipAvailable{});
  static_cast<void>(rig_->Render());
  const Layout& layout = rig_->ui->GetLayout();
  skip = layout.Find(umbra::ui::ControlId::kSkipAd);
  ASSERT_NE(skip, nullptr);
  const Point available = skip->hit.Centre();
  const Point reserved = layout.provider_reserved.Centre();
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, available.x, available.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, reserved.x, reserved.y));
  EXPECT_EQ(SkipRequests(), 0);

  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, available.x, available.y));
  EXPECT_EQ(SkipRequests(), 0);
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, available.x, available.y));
  EXPECT_EQ(SkipRequests(), 1);
  EXPECT_TRUE(Calls().empty());
}

TEST_P(DesktopUiInputTest, KeyboardRequestsSkipWhenItGainsFocus) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Send(umbra::ui::AdBreakStarted{.skippable = true});
  static_cast<void>(rig_->Render());
  Send(Key(SDLK_TAB));
  rig_->harness.Send(umbra::ui::AdSkipAvailable{});
  static_cast<void>(rig_->Render());
  EXPECT_EQ(SkipRequests(), 0);
  Send(Key(SDLK_RETURN));
  EXPECT_EQ(SkipRequests(), 1);
  EXPECT_TRUE(Calls().empty());
}

void DesktopUiInputTest::ExpectLearnMoreClickThrough(std::int32_t width,
                                                     bool has_label) {
  RigOptions options = Options();
  options.width = width;
  SetUpRig(options);
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Send(umbra::ui::AdBreakStarted{.click_through = true});
  static_cast<void>(rig_->Render());
  const Layout& layout = rig_->ui->GetLayout();
  const ControlLayout* learn_more =
      layout.Find(umbra::ui::ControlId::kAdLearnMore);
  ASSERT_NE(learn_more, nullptr);
  ASSERT_EQ(learn_more->label.has_value(), has_label);
  const Point centre = learn_more->hit.Centre();
  const Point reserved = layout.provider_reserved.Centre();
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, reserved.x, reserved.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, reserved.x, reserved.y));
  EXPECT_EQ(ClickThroughRequests(), 0);
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, centre.x, centre.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, reserved.x, reserved.y));
  EXPECT_EQ(ClickThroughRequests(), 0);

  Send(MouseMotion(centre.x, centre.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, centre.x, centre.y));
  EXPECT_EQ(ClickThroughRequests(), 0);
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, centre.x, centre.y));
  EXPECT_EQ(ClickThroughRequests(), 1);
  EXPECT_EQ(SkipRequests(), 0);
  EXPECT_TRUE(Calls().empty());
}

TEST_P(DesktopUiInputTest, MouseOpensTheClickThroughFromLearnMore) {
  ExpectLearnMoreClickThrough(620, true);
}

TEST_P(DesktopUiInputTest, MouseOpensTheClickThroughFromCompactLearnMore) {
  ExpectLearnMoreClickThrough(619, false);
}

TEST_P(DesktopUiInputTest, LearnMoreIsNotDrawnWithoutAClickThrough) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Send(umbra::ui::AdBreakStarted{.skippable = true});
  static_cast<void>(rig_->Render());
  EXPECT_EQ(rig_->ui->GetLayout().Find(umbra::ui::ControlId::kAdLearnMore),
            nullptr);
}

TEST_P(DesktopUiInputTest, KeyboardOpensTheClickThroughFromLearnMore) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Send(umbra::ui::AdBreakStarted{.click_through = true});
  static_cast<void>(rig_->Render());
  for (int presses = 0;
       presses < 8 && FocusTarget() != umbra::ui::ControlId::kAdLearnMore;
       ++presses) {
    Send(Key(SDLK_TAB));
    static_cast<void>(rig_->Render());
  }
  ASSERT_EQ(FocusTarget(), umbra::ui::ControlId::kAdLearnMore);
  Send(Key(SDLK_ESCAPE));
  EXPECT_EQ(ClickThroughRequests(), 0);
  Send(Key(SDLK_RETURN));
  EXPECT_EQ(ClickThroughRequests(), 1);
  EXPECT_EQ(SkipRequests(), 0);
}

TEST_P(DesktopUiInputTest, SpaceTogglesPlayback) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  Send(Key(SDLK_SPACE));
  EXPECT_EQ(CountCalls(Calls(), "pause"), 1U);
  Send(Key(SDLK_K));
  EXPECT_EQ(CountCalls(Calls(), "play"), 1U);
}

TEST_P(DesktopUiInputTest, ErrorActionsRetryAndLeaveFullscreen) {
  int retried = 0;
  RigOptions options = Options();
  options.ui.retry_playback = [&retried] { ++retried; };
  rig_ = MakeRig(options);
  if (rig_ == nullptr) {
    return;
  }
  testing::Failed(rig_->harness);
  rig_->harness.Driver().NotifyPresentation(
      umbra::ui::PresentationMode::kFullscreen);
  static_cast<void>(rig_->Render());

  const auto& error = rig_->ui->GetLayout().error;
  ASSERT_TRUE(error.has_value());
  ASSERT_EQ(error->buttons.size(), 3U);
  ASSERT_EQ(error->buttons.front().action, ErrorAction::kRetry);
  ASSERT_EQ(error->buttons.back().action, ErrorAction::kLeaveFullscreen);
  const Point exit = error->buttons.back().hit.Centre();

  Send(Key(SDLK_TAB));
  Send(Key(SDLK_RETURN));
  EXPECT_EQ(retried, 1);
  Send(Key(SDLK_TAB));
  Send(Key(SDLK_TAB));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, exit.x, exit.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, exit.x, exit.y));
  const auto requests = PresentationRequests();
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests.front(), umbra::ui::PresentationMode::kInline);
  rig_->harness.Driver().NotifyPresentation(
      umbra::ui::PresentationMode::kInline);
  static_cast<void>(rig_->Render());
  Send(Key(SDLK_RETURN));
  EXPECT_EQ(retried, 2);
}

TEST_P(DesktopUiInputTest, FatalErrorCancelsAnInProgressSeek) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  const auto* seek = rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  const Point point = seek->track.Centre();
  const float dragged = seek->track.x + (seek->track.width * 3 / 4);
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, point.x, point.y));
  Send(MouseMotion(dragged, point.y, SDL_BUTTON_LMASK));
  ASSERT_FALSE(Seeks(Calls()).empty());
  rig_->harness.Send(umbra::ui::PlaybackFailed{
      .code = umbra::base::ErrorCode::kNetworkTimeout});
  static_cast<void>(rig_->Render());
  EXPECT_TRUE(std::holds_alternative<umbra::ui::scrub::Idle>(
      rig_->harness.Driver().State().scrub));

  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, point.x, point.y));
  testing::Playing(rig_->harness);
  static_cast<void>(rig_->Render());
  Calls().clear();
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, point.x, point.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, point.x, point.y));
  EXPECT_FALSE(Seeks(Calls()).empty());
}

TEST_P(DesktopUiInputTest, EscapeUsesLatestFullscreenStateBeforeNextFrame) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Driver().NotifyPresentation(
      umbra::ui::PresentationMode::kFullscreen);
  rig_->ui->HandleEvent(Key(SDLK_ESCAPE));
  const auto requests = PresentationRequests();
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests.front(), umbra::ui::PresentationMode::kInline);
}

TEST_P(DesktopUiInputTest, EscapeAfterLeavingFullscreenDoesNotRequestExit) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Driver().NotifyPresentation(
      umbra::ui::PresentationMode::kFullscreen);
  static_cast<void>(rig_->Render());
  rig_->harness.Driver().NotifyPresentation(
      umbra::ui::PresentationMode::kInline);
  rig_->ui->HandleEvent(Key(SDLK_ESCAPE));
  EXPECT_TRUE(PresentationRequests().empty());
}

TEST_P(DesktopUiInputTest, ClickingTheSeekBarUsesTheDefaultSeekMode) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  rig_->harness.Driver().SetDefaultSeekMode(umbra::ui::DefaultSeekMode::kFast);
  const ControlLayout* seek =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  const Point point = seek->track.Centre();
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, point.x, point.y));
  EXPECT_TRUE(Calls().empty());
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, point.x, point.y));
  const std::vector<SeekCall> seeks = Seeks(Calls());
  ASSERT_EQ(seeks.size(), 1U);
  EXPECT_FALSE(seeks.front().precise);
  EXPECT_NEAR(static_cast<double>(seeks.front().position_us), 300'000'000.0,
              100.0);
}

TEST_P(DesktopUiInputTest, DraggingTheSeekBarScrubsAndSeeksOnRelease) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  const ControlLayout* seek =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  const float y = seek->track.Centre().y;
  const float start = seek->track.x + (seek->track.width / 2);
  const float end = seek->track.x + (seek->track.width * 3 / 4);
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, start, y));
  EXPECT_TRUE(Calls().empty());
  Send(MouseMotion(end, y, SDL_BUTTON_LMASK));
  const std::vector<SeekCall> previews = Seeks(Calls());
  ASSERT_EQ(previews.size(), 1U);
  EXPECT_TRUE(previews.front().precise);
  EXPECT_NEAR(static_cast<double>(previews.front().position_us), 450'000'000.0,
              2'000'000.0);
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, end, y));
  const std::vector<SeekCall> seeks = Seeks(Calls());
  ASSERT_FALSE(seeks.empty());
  EXPECT_TRUE(seeks.back().precise);
  EXPECT_NEAR(static_cast<double>(seeks.back().position_us), 450'000'000.0,
              2'000'000.0);
}

TEST_P(DesktopUiInputTest, AScrollStartsAtTheExtrapolatedPlayheadAndCommits) {
  RigOptions options = Options();
  options.config.drag_seek_mode = umbra::ui::DragSeekMode::kFast;
  SetUpRig(options);
  if (rig_ == nullptr) {
    return;
  }
  const ControlLayout* seek =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  SDL_Event wheel{};
  wheel.wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.x = -seek->track.width / 40;
  wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
  wheel.wheel.mouse_x = seek->track.Centre().x;
  wheel.wheel.mouse_y = seek->track.Centre().y;
  Send(wheel);
  EXPECT_TRUE(Seeks(Calls()).empty());
  EXPECT_FALSE(
      rig_->harness.Driver().TakeSnapshot()->seek_bar.scrub.has_value());

  rig_->harness.AdvanceMillis(2000);
  Send(wheel, true);
  const auto initial = rig_->harness.Driver().TakeSnapshot();
  ASSERT_TRUE(initial->seek_bar.scrub.has_value());
  EXPECT_NEAR(static_cast<double>(initial->seek_bar.scrub->position_us),
              380'000'000.0, 1000.0);
  static_cast<void>(rig_->Render());

  rig_->harness.AdvanceMillis(400);
  static_cast<void>(rig_->Render());
  for (const SeekCall& call : Seeks(Calls())) {
    EXPECT_FALSE(call.precise);
  }

  rig_->harness.AdvanceMillis(30);
  static_cast<void>(rig_->Render());
  const std::vector<SeekCall> seeks = Seeks(Calls());
  ASSERT_FALSE(seeks.empty());
  EXPECT_TRUE(seeks.back().precise);
  EXPECT_EQ(seeks.back().position_us, initial->seek_bar.scrub->position_us);
}

TEST_P(DesktopUiInputTest, AScrollOnTheSeekBarShowsExactFramesByDefault) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  const ControlLayout* seek =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  SDL_Event wheel{};
  wheel.wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.x = -seek->track.width / 40;
  wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
  wheel.wheel.mouse_x = seek->track.Centre().x;
  wheel.wheel.mouse_y = seek->track.Centre().y;
  Send(wheel);
  Send(wheel, true);
  static_cast<void>(rig_->Render());

  rig_->harness.AdvanceMillis(400);
  static_cast<void>(rig_->Render());
  EXPECT_TRUE(
      rig_->harness.Driver().TakeSnapshot()->seek_bar.scrub.has_value());
  const std::vector<SeekCall> previews = Seeks(Calls());
  ASSERT_FALSE(previews.empty());
  EXPECT_NEAR(static_cast<double>(previews.front().position_us), 378'000'000.0,
              2'000'000.0);
  for (const SeekCall& call : previews) {
    EXPECT_TRUE(call.precise);
  }

  rig_->harness.AdvanceMillis(30);
  static_cast<void>(rig_->Render());
  EXPECT_FALSE(
      rig_->harness.Driver().TakeSnapshot()->seek_bar.scrub.has_value());
  const std::vector<SeekCall> seeks = Seeks(Calls());
  ASSERT_FALSE(seeks.empty());
  EXPECT_TRUE(seeks.back().precise);
  EXPECT_EQ(seeks.back().position_us, previews.back().position_us);
}

TEST_P(DesktopUiInputTest, AScrollStartsAtTheDrawnLiveEdgeAndLandsBehindIt) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  testing::StartLive(rig_->harness, 558'000'000, true);
  static_cast<void>(rig_->Render());
  const ControlLayout* seek =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  SDL_Event wheel{};
  wheel.wheel.type = SDL_EVENT_MOUSE_WHEEL;
  wheel.wheel.x = -seek->track.width / 40;
  wheel.wheel.mouse_x = seek->track.Centre().x;
  wheel.wheel.mouse_y = seek->track.Centre().y;
  Send(wheel, true);
  const auto preview = rig_->harness.Driver().TakeSnapshot();
  ASSERT_TRUE(preview->seek_bar.scrub.has_value());
  EXPECT_NEAR(preview->seek_bar.scrub->fraction, 0.75, 1e-6);

  rig_->harness.AdvanceMillis(430);
  static_cast<void>(rig_->Render());
  const auto landed = rig_->harness.Driver().TakeSnapshot();
  EXPECT_FALSE(landed->seek_bar.scrub.has_value());
  EXPECT_EQ(landed->seek_bar.playhead.position_us,
            preview->seek_bar.scrub->position_us);
  EXPECT_NEAR(
      PlayheadFraction(landed->seek_bar, landed->seek_bar.playhead.position_us),
      preview->seek_bar.scrub->fraction, 1e-6);
}

TEST_P(DesktopUiInputTest, TouchTapJumpsThePlayheadAndSelectsTabletDensity) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  ASSERT_EQ(rig_->ui->Contexts().density, "desktop");
  const float mouse_target = rig_->ui->CurrentStyle().target;
  const ControlLayout* seek =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  const Point point = seek->track.Centre();
  const Rect desktop_seek_hit = seek->hit;

  SDL_Event press = MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, point.x, point.y);
  press.button.which = SDL_TOUCH_MOUSEID;
  Send(press);
  EXPECT_EQ(rig_->ui->Contexts().density, "desktop");
  press.type = SDL_EVENT_MOUSE_BUTTON_UP;
  press.button.down = false;
  Send(press);
  SDL_Event release{};
  release.type = SDL_EVENT_FINGER_UP;
  const Size viewport = rig_->ui->GetLayout().viewport;
  release.tfinger.x = point.x / viewport.width;
  release.tfinger.y = point.y / viewport.height;
  Send(release);

  const auto& state = rig_->harness.Driver().State();
  EXPECT_NEAR(static_cast<double>(state.media.playhead.position_us),
              300'000'000.0, 100.0);
  EXPECT_EQ(state.media.playhead.rate, 0.0);
  EXPECT_EQ(rig_->ui->Contexts().density, "tablet");
  EXPECT_GT(rig_->ui->CurrentStyle().target, mouse_target);
  static_cast<void>(rig_->Render());
  seek = rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  EXPECT_NE(seek->hit, desktop_seek_hit);
  Send(MouseMotion(point.x, point.y));
  EXPECT_EQ(rig_->ui->Contexts().density, "desktop");
  EXPECT_EQ(rig_->ui->CurrentStyle().target, mouse_target);
  seek = rig_->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  EXPECT_EQ(seek->hit, desktop_seek_hit);
}

TEST_P(DesktopUiInputTest, KeyboardAndPointerAdjustVolume) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  Send(Key(SDLK_UP));
  const std::vector<double> keyed = Volumes(Calls());
  ASSERT_EQ(keyed.size(), 1U);
  EXPECT_NEAR(keyed.front(), 0.75, 1e-6);
  Calls().clear();
  const ControlLayout* mute =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kMute);
  ASSERT_NE(mute, nullptr);
  const Point mute_centre = mute->hit.Centre();
  Send(MouseMotion(mute_centre.x, mute_centre.y));
  const ControlLayout* volume =
      rig_->ui->GetLayout().Find(umbra::ui::ControlId::kVolume);
  ASSERT_NE(volume, nullptr);
  const Point quarter =
      volume->vertical
          ? Point{volume->track.Centre().x,
                  volume->track.Bottom() - (volume->track.height / 4)}
          : Point{volume->track.x + (volume->track.width / 4),
                  volume->track.Centre().y};
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, quarter.x, quarter.y));
  Send(MouseButton(SDL_EVENT_MOUSE_BUTTON_UP, quarter.x, quarter.y));
  const std::vector<double> dragged = Volumes(Calls());
  ASSERT_FALSE(dragged.empty());
  EXPECT_NEAR(dragged.back(), 0.25, 0.01);
}

TEST_P(DesktopUiInputTest, SidewaysVolumePopup) {
  CheckVolumePopup(960, 540, false, "volume_popup_sideways");
}

TEST_P(DesktopUiInputTest, UpwardVolumePopup) {
  CheckVolumePopup(960, 540, true, "volume_popup_upward");
}

TEST_P(DesktopUiInputTest, OpeningVolumeByTouchKeepsTheControlPositions) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  const Layout before = rig_->ui->GetLayout();
  const auto* mute = before.Find(umbra::ui::ControlId::kMute);
  ASSERT_NE(mute, nullptr);
  const Point point = mute->hit.Centre();
  SDL_Event press = MouseButton(SDL_EVENT_MOUSE_BUTTON_DOWN, point.x, point.y);
  press.button.which = SDL_TOUCH_MOUSEID;
  Send(press);
  press.type = SDL_EVENT_MOUSE_BUTTON_UP;
  press.button.down = false;
  Send(press);
  SDL_Event release{};
  release.type = SDL_EVENT_FINGER_UP;
  release.tfinger.x = point.x / before.viewport.width;
  release.tfinger.y = point.y / before.viewport.height;
  Send(release);
  static_cast<void>(rig_->Render());

  EXPECT_EQ(rig_->ui->Contexts().density, "desktop");
  const Layout& after = rig_->ui->GetLayout();
  const auto* popup = after.Find(umbra::ui::ControlId::kVolume);
  ASSERT_NE(popup, nullptr);
  ASSERT_TRUE(after.volume_hover.has_value());
  for (const ControlLayout& control : before.controls) {
    const auto* current = after.Find(control.id);
    ASSERT_NE(current, nullptr);
    EXPECT_EQ(current->hit, control.hit);
  }

  const Point popup_centre = popup->hit.Centre();
  rig_->ui->HandleEvent(MouseMotion(popup_centre.x, popup_centre.y));
  EXPECT_EQ(rig_->ui->GetLayout().Find(umbra::ui::ControlId::kVolume), nullptr);
}

TEST_P(DesktopUiInputTest, TelevisionVolumeIsOutsideTheFocusOrder) {
  RigOptions options = Options();
  options.config.layout = umbra::ui::Layout::kTv;
  SetUpRig(options);
  if (rig_ == nullptr) {
    return;
  }
  const auto volume = umbra::ui::ControlId::kVolume;
  rig_->harness.Driver().Dispatch(umbra::ui::Input{
      umbra::ui::Intent{umbra::ui::FocusControl{.id = volume}}});
  EXPECT_NE(FocusTarget(), volume);
  EXPECT_EQ(rig_->ui->GetLayout().Find(volume), nullptr);
}

TEST_P(DesktopUiInputTest, ArrowKeysSeekOneStep) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  Send(Key(SDLK_RIGHT));
  const std::vector<SeekCall> seeks = Seeks(Calls());
  ASSERT_EQ(seeks.size(), 1U);
  EXPECT_NEAR(static_cast<double>(seeks.front().position_us), 233'000'000.0,
              1'500'000.0);
}

TEST_P(DesktopUiInputTest, VolumeKeyUsesFocusBeforeTheNextFrame) {
  SetUpRig();
  if (rig_ == nullptr) {
    return;
  }
  const auto volume = umbra::ui::ControlId::kVolume;
  ASSERT_EQ(rig_->ui->GetLayout().Find(volume), nullptr);
  rig_->harness.Driver().Dispatch(umbra::ui::Input{
      umbra::ui::Intent{umbra::ui::FocusControl{.id = volume}}});
  ASSERT_EQ(FocusTarget(), volume);
  Send(Key(SDLK_HOME));
  EXPECT_EQ(Volumes(Calls()), std::vector<double>{0.0});
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, DesktopUiGoldenTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

INSTANTIATE_TEST_SUITE_P(
    Presenters, DesktopUiInputTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
