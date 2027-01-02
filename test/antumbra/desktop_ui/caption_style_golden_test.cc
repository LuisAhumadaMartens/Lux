#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fake_port.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "lux/desktop_ui/caption_frame.h"
#include "lux/desktop_ui/desktop_ui.h"
#include "lux/desktop_ui/draw_list.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/desktop_port.h"
#include "penumbra/interface/port_types.h"
#include "scenarios.h"
#include "ui_rig.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"
#include "umbra/text/caption_style.h"

namespace lux::desktop_ui {
namespace {

using testing::Rig;
using testing::UiGpuTest;
using umbra::player::TextCue;
using umbra::player::TextTrack;
using umbra::player::TextTrackKind;

constexpr std::size_t kTrackBudgetBytes = 1U << 20;
constexpr double kPresentationOffsetSeconds = 0.5;
constexpr std::string_view kStyleId = "com.example.captions.outline";

std::string Fixture(const std::string& name) {
  const std::optional<std::string> bytes =
      testing::ReadFile(std::string(LUX_UI_CAPTION_FIXTURE_DIR) + "/" + name);
  EXPECT_TRUE(bytes.has_value()) << name;
  return bytes.value_or(std::string());
}

umbra::text::CaptionAppearance AttachedAppearance() {
  umbra::text::CaptionStyleStore styles;
  const umbra::text::CaptionStyleReport report =
      styles.Register(Fixture("outline_shadow_style.json"));
  EXPECT_TRUE(report.registered);
  EXPECT_TRUE(report.diagnostics.empty());
  umbra::settings::Store store(umbra::settings::GetRegistry(),
                               umbra::settings::Platform::kLinux);
  EXPECT_TRUE(store
                  .Set(umbra::settings::Layer::kUser,
                       umbra::settings::kTextCaptionStyleId,
                       std::string(kStyleId))
                  .ok());
  return umbra::text::ResolveCaptionAppearance(store.TakeSnapshot(), styles,
                                               penumbra::CaptionDefaults{});
}

std::vector<TextCue> PayloadCues(const std::string& fixture) {
  auto track = std::make_unique<TextTrack>(TextTrackKind::kSubtitles, "", "en",
                                           kTrackBudgetBytes);
  track->set_mode(umbra::player::TextTrackMode::kShowing);
  EXPECT_TRUE(umbra::player::internal::LoadTextTrackPayload(
      *track, Fixture(fixture), "", false))
      << fixture;
  const std::vector<TextCue> all = track->cues();
  if (all.empty()) {
    return {};
  }
  track->Update(all.front().start_time + kPresentationOffsetSeconds);
  return track->active_cues();
}

TextCue PlainCue(std::string text) {
  TextCue cue;
  cue.start_time = 0;
  cue.end_time = 1;
  umbra::player::StyledTextRun run;
  run.text = std::move(text);
  cue.runs.push_back(std::move(run));
  return cue;
}

class CaptionStyleGoldenTest : public UiGpuTest {
 protected:
  static void Golden(const std::string& name, std::vector<TextCue> cues,
                     const penumbra::CaptionPreferences& preferences = {}) {
    ASSERT_FALSE(cues.empty()) << name;
    std::unique_ptr<Rig> rig = MakeRig(testing::RigOptions{});
    if (rig == nullptr) {
      return;
    }
    testing::Playing(rig->harness);
    rig->ui->SetCaptionPreferences(preferences);
    rig->ui->SetCaptionAppearance(AttachedAppearance());
    rig->ui->SetCaptionCues(
        std::move(cues),
        static_cast<std::int64_t>(kPresentationOffsetSeconds * 1.0e6));
    testing::ExpectGolden(name, rig->Render());
  }
};

TEST_P(CaptionStyleGoldenTest, PlainWebVttTakesTheAttachedStyle) {
  Golden("caption_style_attached_webvtt", PayloadCues("sidecar.vtt"));
}

TEST_P(CaptionStyleGoldenTest, AuthoredColourAndBackgroundKeepWinning) {
  Golden("caption_style_attached_webvtt_authored",
         PayloadCues("authored_background.vtt"));
}

TEST_P(CaptionStyleGoldenTest, ImscTextTakesTheAttachedStyle) {
  Golden("caption_style_attached_imsc", PayloadCues("imsc_text.ttml"));
}

TEST_P(CaptionStyleGoldenTest, TextColourPreferenceReplacesOnlyTheText) {
  penumbra::CaptionPreferences preferences;
  preferences.text_color =
      penumbra::CaptionColor{.red = 255, .green = 208, .blue = 96};
  Golden("caption_style_attached_text_preference",
         {PlainCue("Style preference caption")}, preferences);
}

TEST_P(CaptionStyleGoldenTest, BackgroundPreferenceReplacesOnlyTheBox) {
  penumbra::CaptionPreferences preferences;
  preferences.background_color =
      penumbra::CaptionColor{.red = 0, .green = 64, .blue = 160};
  preferences.background_opacity = 1.0;
  Golden("caption_style_attached_background_preference",
         {PlainCue("Style preference caption")}, preferences);
}

TEST_P(CaptionStyleGoldenTest, EdgePreferenceReplacesOutlineAndShadow) {
  penumbra::CaptionPreferences preferences;
  preferences.edge_style = penumbra::CaptionEdgeStyle::kRaised;
  Golden("caption_style_attached_edge_preference",
         {PlainCue("Style preference caption")}, preferences);
}

TEST_P(CaptionStyleGoldenTest, SelectingOrRegisteringTheStyleRepaints) {
  std::unique_ptr<Rig> rig = MakeRig(testing::RigOptions{});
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
  auto track =
      player->AddTextTrack(TextTrackKind::kSubtitles, "subtitles", "en");
  ASSERT_TRUE(track->AddCue(PlainCue("Attached style")));
  track->set_mode(umbra::player::TextTrackMode::kShowing);
  testing::Playing(rig->harness);
  penumbra::test::FakePort preferences_port(nullptr);
  penumbra::CaptionPreferences cached;
  umbra::text::CaptionStyleStore styles;
  const auto refresh = [&] {
    RefreshCaptionFrame(*player, preferences_port, *rig->ui,
                        player->current_time(), cached, styles);
    rig->ui->Frame(0);
    return rig->ui->GetDrawList();
  };
  const DrawList bundled = refresh();
  ASSERT_FALSE(
      player->settings().Set("text.caption_style.id", std::string(kStyleId)));
  EXPECT_EQ(refresh(), bundled);
  ASSERT_TRUE(styles.Register(Fixture("outline_shadow_style.json")).registered);
  const DrawList attached = refresh();
  EXPECT_NE(attached, bundled);
  ASSERT_FALSE(
      player->settings().Set("text.caption_style.id",
                             std::string(umbra::text::kBundledCaptionStyleId)));
  EXPECT_EQ(refresh(), bundled);
  ASSERT_FALSE(
      player->settings().Set("text.caption_style.id", std::string(kStyleId)));
  EXPECT_EQ(refresh(), attached);
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, CaptionStyleGoldenTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

}
}
