#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_touch.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "driver_harness.h"
#include "golden_expect.h"
#include "golden_image.h"
#include "harness.h"
#include "lux/desktop_ui/compact_player.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "offscreen_presenter.h"
#include "penumbra/desktop/video/presenter.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "player_fixture.h"
#include "scenarios.h"
#include "theme_caption_appearance.h"
#include "ui_rig.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/json.h"
#include "umbra/base/status.h"
#include "umbra/base/url_redactor.h"
#include "umbra/player/settings_access.h"
#include "umbra/player/text_track.h"
#include "umbra/player_ui/player_ui_adapter.h"
#include "umbra/theme/contract.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/library.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/runtime_loader.h"
#include "umbra/theme/theme_files.h"
#include "umbra/ui/error_facts.h"
#include "umbra/ui/input.h"
#include "umbra/ui/player_menu.h"
#include "umbra/ui/types.h"
#include "umbra/ui/ui_player.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using penumbra::desktop::RgbaImage;
using testing::Rig;
using testing::RigOptions;
using testing::UiGpuTest;
using umbra::base::JsonValue;

constexpr double kThemePixelLimit = 48;

struct OfficialTheme {
  std::string id;
  std::string path;
  std::vector<std::string> schemes;
};

struct FrameClass {
  std::string_view name;
  umbra::ui::Layout layout;
};

constexpr FrameClass kDesktop{.name = "desktop",
                              .layout = umbra::ui::Layout::kDesktop};
constexpr FrameClass kMobile{.name = "mobile",
                             .layout = umbra::ui::Layout::kMobile};
constexpr FrameClass kTv{.name = "tv", .layout = umbra::ui::Layout::kTv};
constexpr std::array<FrameClass, 3> kFrameClasses = {kDesktop, kMobile, kTv};

struct SharedState {
  std::int64_t duration_us = 0;
  std::int64_t position_us = 0;
  std::int64_t buffered_us = 0;
  double volume = 0;
  std::string caption;
  std::vector<std::string> schemes;
  JsonValue frames;
};

JsonValue ReadJson(const std::string& path) {
  const std::optional<std::string> text = testing::ReadFile(path);
  EXPECT_TRUE(text.has_value()) << path;
  absl::StatusOr<JsonValue> parsed = umbra::base::ParseJson(
      text.value_or(std::string()), umbra::base::JsonLimits{});
  EXPECT_TRUE(parsed.ok()) << path << ": " << parsed.status();
  return parsed.ok() ? *std::move(parsed) : JsonValue{};
}

const JsonValue& Member(const JsonValue& object, std::string_view key) {
  static const absl::NoDestructor<JsonValue> kMissing;
  const JsonValue* found = object.Find(key);
  EXPECT_NE(found, nullptr) << "Missing " << key;
  return found == nullptr ? *kMissing : *found;
}

std::string Text(const JsonValue& value) {
  const auto* text = std::get_if<std::string>(&value.value);
  EXPECT_NE(text, nullptr);
  return text == nullptr ? std::string() : *text;
}

std::int64_t Integer(const JsonValue& value) {
  const auto* number = std::get_if<umbra::base::JsonNumber>(&value.value);
  EXPECT_NE(number, nullptr);
  return number == nullptr ? 0 : number->AsInt64().value_or(0);
}

std::vector<JsonValue> Items(const JsonValue& value) {
  const auto* items = std::get_if<JsonValue::Array>(&value.value);
  EXPECT_NE(items, nullptr);
  return items == nullptr ? std::vector<JsonValue>() : *items;
}

SharedState ReadSharedState() {
  constexpr std::int64_t kMicros = 1'000'000;
  const JsonValue file = ReadJson(LUX_UI_THEME_STATE);
  SharedState state{
      .duration_us = Integer(Member(file, "duration_seconds")) * kMicros,
      .position_us = Integer(Member(file, "position_seconds")) * kMicros,
      .buffered_us = Integer(Member(file, "buffered_seconds")) * kMicros,
      .volume =
          static_cast<double>(Integer(Member(file, "volume_percent"))) / 100,
      .caption = Text(Member(file, "caption")),
      .schemes = {},
      .frames = Member(file, "frames")};
  for (const JsonValue& scheme : Items(Member(file, "schemes"))) {
    state.schemes.push_back(Text(scheme));
  }
  return state;
}

std::vector<OfficialTheme> OfficialThemes() {
  const JsonValue index =
      ReadJson(std::string(LUX_UI_THEME_DIR) + "/index.json");
  std::vector<OfficialTheme> themes;
  for (const JsonValue& entry : Items(Member(index, "themes"))) {
    OfficialTheme theme{.id = Text(Member(entry, "id")),
                        .path = Text(Member(entry, "path")),
                        .schemes = {}};
    const JsonValue manifest = ReadJson(std::string(LUX_UI_THEME_DIR) + "/" +
                                        theme.path + "/theme.json");
    for (const JsonValue& scheme : Items(Member(manifest, "schemes"))) {
      theme.schemes.push_back(Text(scheme));
    }
    themes.push_back(std::move(theme));
  }
  return themes;
}

std::string GoldenName(const OfficialTheme& theme, const FrameClass& frame,
                       std::string_view scheme) {
  return "theme_" + theme.path + "_" + std::string(frame.name) + "_" +
         std::string(scheme);
}

class ThemeSettingsPlayer final : public umbra::player::test::PlayerFixture {
 public:
  umbra::ui::UiConfig Config(std::string_view theme_settings,
                             umbra::ui::Layout layout) {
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
      config = umbra::player_ui::UiConfigFromSettings(*player_, layout, false);
      umbra::player_ui::ApplyThemeClock(config, theme_settings, 1);
    });
    Destroy();
    return config;
  }

 private:
  void TestBody() override {}
};

umbra::ui::TrackCatalogue PanelTracks();

TEST(CompactPlayerLayoutTest, PlaybackMomentsInEveryOfficialTheme) {
  using umbra::ui::ControlId;
  auto text = TextShaper::Create(EmbeddedFontData());
  ASSERT_TRUE(text.ok()) << text.status();
  const auto official = OfficialThemes();
  ASSERT_EQ(official.size(), 17U);
  for (const OfficialTheme& theme : official) {
    SCOPED_TRACE(theme.id);
    auto opened = OpenDesktopTheme(
        ThemeRequest{.id = theme.id, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    auto style = StyleOf(*opened->feed);
    ASSERT_TRUE(style.ok()) << style.status();
    auto config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                               umbra::ui::Layout::kDesktop);
    config.theme_layout = opened->layout;
    config.themed_menu = true;
    config.statistics = true;
    config.error_details = true;
    ASSERT_TRUE(config.compact_replay && config.compact_statistics &&
                config.compact_settings_menu && config.compact_messages &&
                config.compact_ad_actions);
    const bool edge =
        theme.id.ends_with(".laser") || theme.id.ends_with(".beam");
    EXPECT_EQ(config.compact_touch_seek_captions, edge);
    EXPECT_EQ(config.compact_reconnect_in_bar,
              theme.id.ends_with(".daylight") || theme.id.ends_with(".opal"));
    for (const Size viewport : {Size{240, 135}, Size{300, 169}, Size{339, 191},
                                Size{340, 191}, Size{300, 450}}) {
      SCOPED_TRACE(absl::StrCat(viewport.width, "x", viewport.height));
      const bool compact = IsNarrowLandscape(viewport);
      const Rect frame{0, 0, viewport.width, viewport.height};
      for (const Locale locale :
           {Locale::kEnglish, Locale::kCatalan, Locale::kPseudoMirrored}) {
        const StringCatalogue catalogue(locale);
        config.rtl = locale == Locale::kPseudoMirrored;
        for (const bool touch : {false, true}) {
          SCOPED_TRACE(
              absl::StrCat(static_cast<int>(locale), " touch=", touch));
          umbra::ui::Harness harness(config);
          testing::Start(harness);
          harness.Send(
              umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(
                                     PanelTracks(), "", {}, false, true)});
          harness.Send(umbra::ui::PresentationAvailabilityChanged{
              .mode = umbra::ui::PresentationMode::kFullscreen,
              .available = true});
          harness.Send(umbra::ui::UseInput{
              .kind = touch ? umbra::ui::InputKind::kTouch
                            : umbra::ui::InputKind::kPointer});
          auto model = *harness.Snapshot();
          LayoutInput input{.viewport = viewport,
                            .view_model = &model,
                            .style = &*style,
                            .shaper = text->get(),
                            .catalogue = &catalogue,
                            .volume_touch = touch};
          const auto within = [&](const Rect& rect) {
            EXPECT_GE(rect.x, frame.x);
            EXPECT_GE(rect.y, frame.y);
            EXPECT_LE(rect.Right(), frame.Right() + 0.01F);
            EXPECT_LE(rect.Bottom(), frame.Bottom() + 0.01F);
          };
          const auto active = ComputeLayout(input);
          const auto* active_seek = active.Find(ControlId::kSeekBar);
          ASSERT_NE(active_seek, nullptr);

          umbra::player::TextCue cue;
          cue.start_time = 0;
          cue.end_time = 1;
          umbra::player::StyledTextRun run;
          run.text = "Subtitles";
          cue.runs.push_back(std::move(run));
          const std::vector cues{cue};
          const auto paints_caption = [&](const Layout& layout,
                                          bool seek = false) {
            FrameInput paint;
            paint.view_model = &model;
            paint.layout = &layout;
            paint.style = &*style;
            paint.shaper = text->get();
            paint.catalogue = &catalogue;
            paint.chrome_alpha = 1;
            paint.viewport = viewport;
            paint.captions = &cues;
            paint.media_time_us = 500'000;
            paint.touch_seek_down = seek;
            const auto shown = Compose(paint).Commands().size();
            paint.captions = nullptr;
            return shown > Compose(paint).Commands().size();
          };
          if (touch && compact && edge) {
            EXPECT_TRUE(paints_caption(active));
            EXPECT_FALSE(paints_caption(active, true));
          }

          const auto next_card = testing::NextCard();
          harness.Send(umbra::ui::ReportUpNext{.available = true});
          harness.Send(umbra::ui::PlaybackEnded{});
          model = *harness.Snapshot();
          const auto ended = ComputeLayout(input);
          EXPECT_EQ(ended.compact_ending, compact);
          if (compact) {
            EXPECT_EQ(ended.Find(ControlId::kSeekBar), nullptr);
            EXPECT_FALSE(ended.HitTest(active_seek->track.Centre()) ==
                         ControlId::kSeekBar);
            EXPECT_EQ(ended.Find(ControlId::kPlayPause), nullptr);
            const auto* replay = ended.Find(ControlId::kReplayCentre);
            std::string controls;
            for (const auto& item : ended.controls) {
              absl::StrAppend(&controls, static_cast<int>(item.id), " hit ",
                              item.hit.x, ",", item.hit.y, ",", item.hit.width,
                              ",", item.hit.height, " icon ", item.icon.x, ",",
                              item.icon.y, ",", item.icon.width, ",",
                              item.icon.height, " ");
            }
            ASSERT_NE(replay, nullptr) << controls;
            EXPECT_FLOAT_EQ(replay->icon.Centre().x, viewport.width / 2);
            EXPECT_FLOAT_EQ(replay->icon.Centre().y, viewport.height / 2);
            auto tv_model = model;
            tv_model.modes.layout = umbra::ui::Layout::kTv;
            auto television = input;
            television.view_model = &tv_model;
            EXPECT_NE(ComputeLayout(television).Find(ControlId::kPlayPause),
                      nullptr);
            for (const auto id :
                 {ControlId::kSettings, ControlId::kFullscreen}) {
              const auto* control = ended.Find(id);
              ASSERT_NE(control, nullptr) << static_cast<int>(id);
              within(control->hit);
              EXPECT_TRUE(control->hit.Intersected(replay->hit).Empty());
            }
          }
          input.next_video = &next_card;
          const auto up_next = ComputeLayout(input);
          ASSERT_TRUE(up_next.up_next);
          if (compact) {
            EXPECT_FLOAT_EQ(viewport.height - up_next.up_next->card.Bottom(),
                            44);
            EXPECT_EQ(up_next.Find(ControlId::kSeekBar), nullptr);
            ASSERT_NE(up_next.Find(ControlId::kPlayPause), nullptr);
          }
          input.next_video = nullptr;

          model.modes.phase = umbra::ui::PlaybackPhase::kPlaying;
          model.modes.statistics =
              umbra::ui::StatisticsView{.code = std::nullopt, .panel = true};
          StatisticsReadings readings;
          readings.width = 2560;
          readings.height = 1440;
          readings.fps = 60;
          readings.codec = "AV1";
          readings.version = "Development build";
          readings.session =
              "A longer session identifier for the statistics panel";
          input.statistics_readings = &readings;
          input.statistics_scroll = 80;
          const auto statistics = ComputeLayout(input);
          ASSERT_TRUE(statistics.statistics_panel);
          const auto& panel = *statistics.statistics_panel;
          within(panel.close.box);
          ASSERT_TRUE(panel.copy);
          within(panel.copy->box);
          ASSERT_FALSE(panel.rows.empty());
          if (viewport.height <= viewport.width) {
            EXPECT_EQ(panel.rows.front().font_size, 12);
            EXPECT_GT(panel.scroll, 0);
          }
          if (compact) {
            const auto& term = panel.rows.front();
            const auto value = std::ranges::find_if(
                panel.rows, [&](const StatisticsText& row) {
                  return row.alpha == 1 && row.origin.y == term.origin.y;
                });
            ASSERT_NE(value, panel.rows.end());
            const auto leading = [&](const StatisticsText& row) {
              return config.rtl ? panel.panel.Right() - row.origin.x -
                                      row.shaped.advance * row.font_size
                                : row.origin.x - panel.panel.x;
            };
            EXPECT_NEAR(leading(term), 12, 0.01F);
            EXPECT_NEAR(leading(*value) - leading(term), 94, 0.01F);
          }
          model.modes.statistics.reset();

          umbra::ui::Harness menu(config);
          testing::Start(menu);
          menu.Send(
              umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(
                                     PanelTracks(), "", {}, false, true)});
          menu.Send(umbra::ui::Activate{.id = ControlId::kSettings});
          model = *menu.Snapshot();
          const auto settings = ComputeLayout(input);
          ASSERT_TRUE(settings.menu);
          if (compact && settings.menu->look &&
              settings.menu->look->kind == MenuLookKind::kList) {
            for (const auto& row : settings.menu->rows) {
              if (row.category) EXPECT_LE(row.hit.width, 90.01F);
            }
          }
          if (compact &&
              (style->settings_menu == "sheet" ||
               style->settings_menu == "drawer") &&
              settings.menu->title && settings.menu->close &&
              settings.menu->close->icon) {
            within(*settings.menu->close->icon);
            const auto& title = *settings.menu->title;
            const auto metrics = (*text)->Metrics();
            const auto centre =
                title.origin.y -
                (metrics.ascent - metrics.descent) * title.font_size / 2;
            EXPECT_NEAR(centre, settings.menu->close->icon->Centre().y, 0.5F);
          }

          umbra::ui::Harness messages(config);
          testing::Reconnecting(messages);
          model = *messages.Snapshot();
          const auto reconnect = ComputeLayout(input);
          ASSERT_TRUE(reconnect.spinner);
          ASSERT_TRUE(reconnect.reconnecting);
          within(reconnect.reconnecting->bounds);
          if (compact && config.compact_reconnect_in_bar) {
            const float inset = theme.id == "cat.lux.theme.daylight" ? 14 : 22;
            EXPECT_FLOAT_EQ(
                viewport.height - reconnect.reconnecting->bounds.Bottom(),
                inset);
          }
          if (compact && !config.compact_reconnect_in_bar) {
            EXPECT_FLOAT_EQ(
                reconnect.reconnecting->bounds.y - reconnect.spinner->centre.y,
                reconnect.spinner->disc > 0 ? 24 : 20);
          }
          if (compact) EXPECT_FALSE(paints_caption(reconnect));
          model.modes.reconnecting.reset();
          const auto loading = ComputeLayout(input);
          EXPECT_TRUE(loading.spinner);
          if (compact) EXPECT_FALSE(paints_caption(loading));

          umbra::ui::Harness notice(config);
          testing::Noticed(notice);
          model = *notice.Snapshot();
          const auto warning = ComputeLayout(input);
          ASSERT_TRUE(warning.notice);
          within(warning.notice->card);
          if (compact) {
            EXPECT_TRUE(warning.notice->close.Empty());
            EXPECT_TRUE(warning.notice->icon.Empty());
            EXPECT_FALSE(paints_caption(warning));
            if (locale == Locale::kEnglish) {
              EXPECT_LE(warning.notice->lines.size(), 2U);
            }
          }

          umbra::ui::Harness failure(config);
          testing::Start(failure);
          umbra::ui::ErrorFacts facts;
          facts.server_reply = 503;
          failure.Send(umbra::ui::PlaybackFailed{
              .code = umbra::base::ErrorCode::kNetworkServerError,
              .facts = std::move(facts)});
          model = *failure.Snapshot();
          ASSERT_TRUE(model.modes.error);
          ASSERT_TRUE(model.modes.error->details);
          if (compact && theme.id.ends_with(".beam")) {
            model.modes.error->code = umbra::base::ErrorCode::kCodecUnsupported;
            const auto card = ComputeLayout(input);
            ASSERT_TRUE(card.error);
            ASSERT_FALSE(card.error->title.empty());
            if (viewport.width == 240 && locale == Locale::kCatalan) {
              EXPECT_EQ(card.error->title.size(), 2U);
            }
            for (const auto& line : card.error->title) {
              const float centre =
                  line.origin.x + (line.shaped.advance * line.font_size / 2);
              EXPECT_NEAR(centre, viewport.width / 2, 0.5F);
            }
            model.modes.error->code =
                umbra::base::ErrorCode::kNetworkServerError;
          }
          auto& details = *model.modes.error->details;
          details.open = true;
          details.rows.resize(
              12,
              {.label_key = "error.detail.reason",
               .value =
                   "The server is temporarily unable to serve the request"});
          const auto initial = ComputeLayout(input);
          ASSERT_TRUE(initial.error && initial.error->details);
          EXPECT_EQ(initial.error->details->scroll_area.has_value(), compact);
          if (compact) {
            input.error_details_scroll = 65;
            const auto scrolled = ComputeLayout(input);
            ASSERT_TRUE(scrolled.error && scrolled.error->details);
            EXPECT_GT(scrolled.error->details->scroll, 0);
            ASSERT_TRUE(initial.error->details->heading);
            ASSERT_TRUE(scrolled.error->details->heading);
            EXPECT_EQ(initial.error->details->heading->origin,
                      scrolled.error->details->heading->origin);
            const auto back = std::ranges::find_if(
                scrolled.error->buttons, [](const ErrorButton& button) {
                  return button.action == ErrorAction::kBack;
                });
            ASSERT_NE(back, scrolled.error->buttons.end());
            within(back->hit);
            EXPECT_FLOAT_EQ(scrolled.error->details->scroll_area->y, 34);
            EXPECT_LE(back->hit.Bottom(), 34);
            input.error_details_scroll = 0;
          }

          umbra::ui::Harness ad(config);
          testing::AdLearnMoreFocused(ad);
          ad.Send(umbra::ui::PresentationAvailabilityChanged{
              .mode = umbra::ui::PresentationMode::kFullscreen,
              .available = true});
          ad.Send(umbra::ui::AdSkipAvailable{});
          model = *ad.Snapshot();
          const auto ads = ComputeLayout(input);
          ASSERT_TRUE(ads.ad_bar);
          const auto* skip = ads.Find(ControlId::kSkipAd);
          ASSERT_NE(skip, nullptr);
          if (compact) {
            EXPECT_TRUE(skip->icon.Empty());
            ad.Send(umbra::ui::ReportAdVolume{.fits = false});
            ad.Send(umbra::ui::VolumeChanged{.volume = 0, .muted = true});
            model = *ad.Snapshot();
            const auto muted = ComputeLayout(input);
            const auto* muted_skip = muted.Find(ControlId::kSkipAd);
            ASSERT_NE(muted_skip, nullptr);
            EXPECT_TRUE(muted_skip->icon.Empty());
            EXPECT_FLOAT_EQ(skip->hit.Centre().x, muted_skip->hit.Centre().x);
            EXPECT_NE(muted.Find(ControlId::kMute), nullptr);
            for (const auto* layout : {&ads, &muted}) {
              ASSERT_FALSE(layout->provider_reserved.Empty());
              for (const auto& control : layout->controls) {
                EXPECT_TRUE(
                    control.hit.Intersected(layout->provider_reserved).Empty());
              }
            }
            for (const auto id :
                 {ControlId::kPlayPause, ControlId::kAdLearnMore,
                  ControlId::kFullscreen}) {
              const auto* control = ads.Find(id);
              ASSERT_NE(control, nullptr) << static_cast<int>(id);
              within(control->hit);
              EXPECT_NEAR(control->hit.Centre().y, skip->hit.Centre().y, 0.5F);
            }
          }
        }
      }
    }
  }
}

TEST(CompactPlayerLayoutTest, PauseAndFocusAcrossPlayerWidths) {
  using umbra::ui::ControlId;
  using umbra::ui::InputKind;
  auto text = TextShaper::Create(EmbeddedFontData());
  ASSERT_TRUE(text.ok()) << text.status();
  const StringCatalogue catalogue(Locale::kEnglish);
  for (const OfficialTheme& theme : OfficialThemes()) {
    SCOPED_TRACE(theme.id);
    const auto opened = OpenDesktopTheme(
        ThemeRequest{.id = theme.id, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    const auto style = StyleOf(*opened->feed);
    ASSERT_TRUE(style.ok()) << style.status();
    const auto desktop = ThemeSettingsPlayer().Config(
        opened->feed->Settings(), umbra::ui::Layout::kDesktop);
    for (const Size viewport :
         {Size{240, 135}, Size{300, 169}, Size{339, 191}, Size{340, 192},
          Size{400, 225}, Size{560, 315}, Size{960, 540}}) {
      SCOPED_TRACE(viewport.width);
      for (const std::string_view mode : {"mouse", "touch", "keyboard", "TV"}) {
        SCOPED_TRACE(mode);
        const bool touch = mode == "touch";
        const bool remote = mode == "TV";
        const bool keyboard = mode == "keyboard";
        auto config = desktop;
        config.layout =
            remote ? umbra::ui::Layout::kTv : umbra::ui::Layout::kDesktop;
        std::vector<umbra::theme::Diagnostic> diagnostics;
        config.theme_layout = opened->feed->SelectLayout(
            remote ? "tv" : "desktop", {}, diagnostics);
        umbra::ui::Harness harness(config);
        testing::Start(harness);
        harness.Send(umbra::ui::PresentationAvailabilityChanged{
            .mode = umbra::ui::PresentationMode::kFullscreen,
            .available = true});
        harness.Send(umbra::ui::UseInput{.kind = remote ? InputKind::kRemote
                                                 : touch
                                                     ? InputKind::kTouch
                                                     : InputKind::kPointer});
        if (remote) {
          harness.Send(umbra::ui::FocusChrome{});
        } else if (keyboard) {
          harness.Send(
              umbra::ui::KeyboardInput{.intent = umbra::ui::FocusTraverse{}});
          harness.Send(umbra::ui::FocusControl{.id = ControlId::kPlayPause});
        }
        auto model = *harness.Snapshot();
        ASSERT_EQ(model.modes.phase, umbra::ui::PlaybackPhase::kPlaying);
        LayoutInput input{.viewport = viewport,
                          .view_model = &model,
                          .style = &*style,
                          .shaper = text->get(),
                          .catalogue = &catalogue,
                          .volume_touch = touch};
        const auto playing = ComputeLayout(input);
        const auto* bar = playing.Find(ControlId::kPlayPause);
        const bool centre =
            playing.centre_play && playing.centre_play->pressable;
        const bool centre_expected =
            touch && viewport.width >= 340 &&
            model.layout.centre_play != umbra::ui::CentrePlay::kNone;
        ASSERT_EQ(centre, centre_expected);
        ASSERT_EQ(bar == nullptr, centre);
        const Rect target = centre ? playing.centre_play->box : bar->hit;
        const Rect face = centre ? playing.centre_play->box : bar->icon;
        EXPECT_GE(target.x, -0.01F);
        EXPECT_GE(target.y, -0.01F);
        EXPECT_LE(target.Right(), viewport.width + 0.01F);
        EXPECT_LE(target.Bottom(), viewport.height + 0.01F);
        if (!centre) {
          EXPECT_EQ(playing.HitTest(face.Centre()), ControlId::kPlayPause);
        }
        std::vector<std::pair<ControlId, Rect>> faces;
        if (centre) faces.emplace_back(ControlId::kPlayPause, face);
        for (const auto& control : playing.controls) {
          const Rect& bounds = control.icon;
          if (bounds.Empty() || control.id == ControlId::kSeekBar ||
              control.id == ControlId::kVolume)
            continue;
          SCOPED_TRACE(static_cast<int>(control.id));
          EXPECT_GE(bounds.x, -0.01F);
          EXPECT_GE(bounds.y, -0.01F);
          EXPECT_LE(bounds.Right(), viewport.width + 0.01F);
          EXPECT_LE(bounds.Bottom(), viewport.height + 0.01F);
          for (const auto& [id, other] : faces) {
            EXPECT_TRUE(bounds.Intersected(other).Empty())
                << static_cast<int>(id);
          }
          faces.emplace_back(control.id, bounds);
        }
        if (remote || keyboard) {
          ASSERT_EQ(model.focus.target, ControlId::kPlayPause);
          FrameInput frame;
          frame.view_model = &model;
          frame.layout = &playing;
          frame.style = &*style;
          frame.shaper = text->get();
          frame.catalogue = &catalogue;
          frame.interaction.keyboard = true;
          frame.chrome_alpha = 1;
          frame.viewport = viewport;
          const auto has_focus_face = [](const DrawList& paint, Point centre,
                                         float maximum_width) {
            return std::ranges::any_of(paint.Commands(), [&](const auto& item) {
              const auto* shape = std::get_if<RoundedRectCommand>(&item);
              return shape != nullptr && shape->rect.Contains(centre) &&
                     shape->rect.width <= maximum_width &&
                     ((shape->fill.red > 0.9F && shape->fill.green > 0.9F &&
                       shape->fill.blue > 0.9F && shape->fill.alpha > 0.9F) ||
                      (shape->border_width > 0 && shape->border.alpha > 0));
            });
          };
          model.focus.target.reset();
          const auto unfocused = Compose(frame);
          for (const auto& control : playing.controls) {
            if (control.icon.Empty() || control.id == ControlId::kSeekBar ||
                control.id == ControlId::kVolume)
              continue;
            SCOPED_TRACE(static_cast<int>(control.id));
            model.focus.target = control.id;
            const float maximum_width = control.hit.width + 32;
            EXPECT_TRUE(has_focus_face(Compose(frame), control.icon.Centre(),
                                       maximum_width));
            EXPECT_FALSE(has_focus_face(unfocused, control.icon.Centre(),
                                        maximum_width));
          }
        }
        model.modes.phase = umbra::ui::PlaybackPhase::kBuffering;
        model.modes.spinner = true;
        const auto buffering = ComputeLayout(input);
        EXPECT_EQ(buffering.Find(ControlId::kPlayPause) == nullptr, centre);
        EXPECT_EQ(buffering.centre_play && buffering.centre_play->pressable,
                  centre);
        if (!centre) {
          const auto* pause = buffering.Find(ControlId::kPlayPause);
          ASSERT_NE(pause, nullptr);
          EXPECT_EQ(buffering.HitTest(pause->icon.Centre()),
                    ControlId::kPlayPause);
        }

        if (touch) {
          harness.Send(umbra::ui::TogglePlay{});
          harness.Send(umbra::ui::PlaybackPaused{});
          model = *harness.Snapshot();
          ASSERT_EQ(model.modes.phase, umbra::ui::PlaybackPhase::kPaused);
          const auto paused = ComputeLayout(input);
          EXPECT_EQ(paused.Find(ControlId::kPlayPause) == nullptr, centre);
          EXPECT_EQ(paused.centre_play && paused.centre_play->pressable,
                    centre);
        }
        harness.Send(umbra::ui::PlaybackEnded{});
        model = *harness.Snapshot();
        const auto ended = ComputeLayout(input);
        if (viewport.width < 340) {
          EXPECT_TRUE(ended.compact_ending);
          EXPECT_EQ(ended.Find(ControlId::kSeekBar), nullptr);
          EXPECT_EQ(ended.Find(ControlId::kPlayPause) != nullptr, remote);
        } else {
          EXPECT_FALSE(ended.compact_ending);
          model.modes.compact_replay = false;
          const auto legacy = ComputeLayout(input);
          for (const auto id : {ControlId::kPlayPause, ControlId::kSeekBar,
                                ControlId::kReplayCentre}) {
            const auto* control = ended.Find(id);
            const auto* baseline = legacy.Find(id);
            ASSERT_EQ(control != nullptr, baseline != nullptr);
            if (control != nullptr) EXPECT_EQ(control->hit, baseline->hit);
          }
        }
      }
    }
  }
}

void Present(testing::DriverHarness& harness, const SharedState& state) {
  harness.Prepare(true);
  harness.Send(umbra::ui::DurationChanged{.duration_us = state.duration_us,
                                          .live = false});
  harness.Send(
      umbra::ui::SeekableChanged{.start_us = 0, .end_us = state.duration_us});
  harness.Send(umbra::ui::BufferedChanged{
      .ranges = {
          umbra::ui::TimeRange{.start_us = 0, .end_us = state.buffered_us}}});
  harness.Send(
      umbra::ui::VolumeChanged{.volume = state.volume, .muted = false});
  harness.Send(umbra::ui::TimeUpdate{.position_us = state.position_us,
                                     .anchor_us = harness.NowMicros()});
  harness.Send(umbra::ui::TogglePlay{});
  harness.Send(umbra::ui::PlaybackPaused{});
}

umbra::player::TextCue Caption(const SharedState& state) {
  const double position = static_cast<double>(state.position_us) / 1'000'000;
  umbra::player::TextCue cue;
  cue.start_time = position - 1;
  cue.end_time = position + 1;
  umbra::player::StyledTextRun run;
  run.text = state.caption;
  cue.runs.push_back(std::move(run));
  return cue;
}

class ThemeMatrixTest : public UiGpuTest {
 protected:
  static std::optional<RgbaImage> RenderFrame(
      const std::shared_ptr<umbra::theme::ThemeFeed>& feed,
      const FrameClass& frame, const std::string& scheme,
      const SharedState& state,
      std::optional<penumbra::desktop::PixelSize> window = std::nullopt,
      Rect* seek_track = nullptr,
      const std::function<void(testing::DriverHarness&)>& prepare = nullptr,
      std::shared_ptr<penumbra::desktop::testing::OffscreenPresenter>*
          presenter = nullptr,
      std::optional<bool>* volume_vertical = nullptr, bool caption = true) {
    const JsonValue& size = Member(state.frames, frame.name);
    const std::int64_t width =
        window.has_value() ? window->width : Integer(Member(size, "width"));
    const std::int64_t height =
        window.has_value() ? window->height : Integer(Member(size, "height"));
    if (width <= 0 || height <= 0 || !std::in_range<std::int32_t>(width) ||
        !std::in_range<std::int32_t>(height)) {
      ADD_FAILURE() << "Invalid viewport dimensions for " << frame.name;
      return std::nullopt;
    }
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = static_cast<std::int32_t>(width);
    options.height = static_cast<std::int32_t>(height);
    options.config =
        ThemeSettingsPlayer().Config(feed->Settings(), frame.layout);
    options.config.theme_layout =
        feed->SelectLayout(frame.name, {}, diagnostics);
    EXPECT_NE(options.config.theme_layout, nullptr) << frame.name;
    options.ui.theme = feed;
    options.ui.contexts.scheme = scheme;
    options.ui.contexts.density = Text(Member(size, "density"));
    std::unique_ptr<Rig> rig =
        MakeRig(options, presenter != nullptr ? *presenter : nullptr);
    if (rig == nullptr) {
      return std::nullopt;
    }
    if (presenter != nullptr) {
      *presenter = rig->presenter;
    }
    Present(rig->harness, state);
    if (caption) {
      rig->ui->SetCaptionAppearance(
          testing::ThemeCaptionAppearance(feed->Settings()));
      rig->ui->SetCaptionCues({Caption(state)}, state.position_us);
    }
    if (prepare) {
      prepare(rig->harness);
    }
    RgbaImage image = rig->Render();
    EXPECT_NE(rig->ui->GetLayout().Find(umbra::ui::ControlId::kFullscreen),
              nullptr);
    const ControlLayout* const seek =
        rig->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
    EXPECT_NE(seek, nullptr);
    if (seek != nullptr && seek_track != nullptr) {
      *seek_track = seek->track;
    }
    const ControlLayout* const volume =
        rig->ui->GetLayout().Find(umbra::ui::ControlId::kVolume);
    if (volume != nullptr && volume_vertical != nullptr) {
      *volume_vertical = volume->vertical;
    }
    return image;
  }

  static int Difference(const RgbaImage& image, std::size_t first,
                        std::size_t second) {
    int most = 0;
    for (std::size_t part = 0; part < 3; ++part) {
      most = std::max(most, std::abs(image.pixels[first + part] -
                                     image.pixels[second + part]));
    }
    return most;
  }

  static int BlurredRows(const RgbaImage& image, const Rect& track) {
    const auto width = static_cast<std::size_t>(image.size.width);
    const auto column = static_cast<std::size_t>(track.x + (track.width / 4));
    const auto top = static_cast<std::size_t>(track.y) - 4;
    const auto rows = static_cast<std::size_t>(track.height) + 9;
    const auto at = [&](std::size_t row) {
      return (((top + row) * width) + column) * 4;
    };
    const std::size_t ink = at(4 + static_cast<std::size_t>(track.height / 2));
    const int whole = Difference(image, ink, at(0));
    int blurred = 0;
    for (std::size_t row = 0;
         row < rows && top + row < static_cast<std::size_t>(image.size.height);
         ++row) {
      const int part = Difference(image, at(row), at(0));
      blurred += part * 4 > whole && part * 10 < whole * 9 ? 1 : 0;
    }
    return blurred;
  }

  static testing::GoldenTolerance ToleranceFor(const RgbaImage& image) {
    return testing::GoldenTolerance{
        .exceeding_fraction =
            kThemePixelLimit / (static_cast<double>(image.size.width) *
                                static_cast<double>(image.size.height)),
        .mean = testing::kMeanLimit};
  }

  static void ExpectFrames(const FrameClass& frame) {
    const SharedState state = ReadSharedState();
    const std::string suffix =
        GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
            ? ""
            : "_" + penumbra::desktop::testing::BackendName(GetParam());
    for (const OfficialTheme& theme : OfficialThemes()) {
      for (const std::string& scheme : theme.schemes) {
        SCOPED_TRACE(GoldenName(theme, frame, scheme));
        const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
            ThemeRequest{.id = theme.id, .options = {}, .layout = {}});
        ASSERT_TRUE(opened.ok()) << opened.status();
        ASSERT_EQ(opened->id, theme.id);
        ASSERT_FALSE(opened->fell_back);
        EXPECT_TRUE(opened->diagnostics.empty());
        const std::optional<RgbaImage> image =
            RenderFrame(opened->feed, frame, scheme, state);
        if (!image.has_value()) {
          return;
        }
        testing::ExpectGolden(GoldenName(theme, frame, scheme), *image, suffix,
                              ToleranceFor(*image));
      }
    }
  }
};

TEST_P(ThemeMatrixTest, TheVolumeSliderOpensTheWayTheThemePicks) {
  const SharedState state = ReadSharedState();
  const std::array<penumbra::desktop::PixelSize, 3> sizes = {
      penumbra::desktop::PixelSize{.width = 960, .height = 540},
      penumbra::desktop::PixelSize{.width = 600, .height = 338},
      penumbra::desktop::PixelSize{.width = 400, .height = 225}};
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  int checked = 0;
  for (const OfficialTheme& theme : OfficialThemes()) {
    SCOPED_TRACE(theme.path);
    const JsonValue manifest = ReadJson(std::string(LUX_UI_THEME_DIR) + "/" +
                                        theme.path + "/theme.json");
    const JsonValue* settings = manifest.Find("settings");
    ASSERT_NE(settings, nullptr);
    const JsonValue* direction = settings->Find("ui.controls.volume_direction");
    if (direction == nullptr) {
      continue;
    }
    ++checked;
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
        ThemeRequest{.id = theme.id, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    for (const penumbra::desktop::PixelSize& size : sizes) {
      SCOPED_TRACE(std::to_string(size.width) + "x" +
                   std::to_string(size.height));
      std::optional<bool> vertical;
      const std::optional<RgbaImage> image = RenderFrame(
          opened->feed, kDesktop, theme.schemes.front(), state, size, nullptr,
          [](testing::DriverHarness& harness) {
            harness.Send(
                umbra::ui::FocusControl{.id = umbra::ui::ControlId::kVolume});
          },
          nullptr, &vertical);
      ASSERT_TRUE(image.has_value());
      ASSERT_TRUE(vertical.has_value());
      EXPECT_EQ(*vertical, size.width >= 480 && Text(*direction) == "upwards");
      const std::string golden = "volume_" + theme.path + "_" +
                                 std::to_string(size.width) + "x" +
                                 std::to_string(size.height);
      testing::ExpectGolden(golden, *image, suffix, ToleranceFor(*image));
    }
  }
  EXPECT_GE(checked, 17);
}

TEST_P(ThemeMatrixTest, FramesForDesktop) { ExpectFrames(kDesktop); }

TEST_P(ThemeMatrixTest, FramesForMobile) { ExpectFrames(kMobile); }

TEST_P(ThemeMatrixTest, FramesForTv) { ExpectFrames(kTv); }

TEST_P(ThemeMatrixTest, AListThemeUsesItsSeparatorBesideLive) {
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.comet", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  const SharedState state = ReadSharedState();
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  constexpr std::array<penumbra::desktop::PixelSize, 4> windows = {
      {{.width = 960, .height = 540},
       {.width = 600, .height = 338},
       {.width = 400, .height = 225},
       {.width = 390, .height = 693}}};
  for (const penumbra::desktop::PixelSize window : windows) {
    const std::optional<RgbaImage> image = RenderFrame(
        opened->feed, kDesktop, "dark", state, window, nullptr,
        testing::LiveBehind<testing::DriverHarness>, nullptr, nullptr, false);
    if (!image.has_value()) {
      return;
    }
    const std::string name = "live_comet_" + std::to_string(window.width);
    testing::ExpectGolden(name, *image, suffix, ToleranceFor(*image));
  }
}

TEST_P(ThemeMatrixTest, MeridianLivePlacesTheBadgeAfterSeek) {
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
      .id = "cat.lux.theme.meridian", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  const SharedState state = ReadSharedState();
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  constexpr std::array<penumbra::desktop::PixelSize, 4> windows = {
      {{.width = 960, .height = 540},
       {.width = 600, .height = 338},
       {.width = 400, .height = 225},
       {.width = 390, .height = 693}}};
  for (const penumbra::desktop::PixelSize window : windows) {
    const std::optional<RgbaImage> image = RenderFrame(
        opened->feed, kDesktop, "dark", state, window, nullptr,
        testing::LiveBehind<testing::DriverHarness>, nullptr, nullptr, false);
    if (!image.has_value()) {
      return;
    }
    const std::string name = "live_meridian_" + std::to_string(window.width);
    testing::ExpectGolden(name, *image, suffix, ToleranceFor(*image));
  }
  std::optional<Rect> previous_track;
  for (const auto& [name, scenario] :
       {std::pair{"live_meridian_tv_edge",
                  testing::LiveAtEdge<testing::DriverHarness>},
        std::pair{"live_meridian_tv_focus",
                  testing::LiveBehindFocused<testing::DriverHarness>}}) {
    Rect track;
    const std::optional<RgbaImage> image =
        RenderFrame(opened->feed, kTv, "dark", state,
                    penumbra::desktop::PixelSize{.width = 1920, .height = 1080},
                    &track, scenario, nullptr, nullptr, false);
    if (!image.has_value()) {
      return;
    }
    if (previous_track.has_value()) {
      EXPECT_EQ(track, *previous_track);
    }
    previous_track = track;
    testing::ExpectGolden(name, *image, suffix, ToleranceFor(*image));
  }
}

umbra::ui::TrackCatalogue PanelTracks() {
  umbra::ui::TrackCatalogue tracks;
  tracks.audio = {
      {.id = "a-en", .label = "English", .language = "en", .selected = true},
      {.id = "a-es", .label = "Español", .language = "es", .selected = false}};
  tracks.quality = {
      {.id = "v0", .label = "", .height = 360, .bitrate_bps = 800'000},
      {.id = "v1", .label = "", .height = 720, .bitrate_bps = 2'500'000},
      {.id = "v2", .label = "", .height = 1080, .bitrate_bps = 5'000'000},
      {.id = "v3",
       .label = "",
       .height = 2160,
       .bitrate_bps = 9'000'000,
       .range = umbra::ui::QualityRange::kPq}};
  tracks.quality.back().current = true;
  tracks.text = {
      {.id = "t-en", .label = "English", .language = "en", .showing = true}};
  return tracks;
}

TEST_P(ThemeMatrixTest, TheCaptionsButtonShowsWhetherSubtitlesShow) {
  const SharedState state = ReadSharedState();
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.dawn", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  struct Picture {
    std::string_view name;
    std::int32_t width;
    std::int32_t height;
    bool showing;
    bool button;
  };
  for (const Picture& picture : {Picture{.name = "960x540",
                                         .width = 960,
                                         .height = 540,
                                         .showing = false,
                                         .button = true},
                                 Picture{.name = "960x540_on",
                                         .width = 960,
                                         .height = 540,
                                         .showing = true,
                                         .button = true},
                                 Picture{.name = "600x338",
                                         .width = 600,
                                         .height = 338,
                                         .showing = false,
                                         .button = true},
                                 Picture{.name = "400x225",
                                         .width = 400,
                                         .height = 225,
                                         .showing = false,
                                         .button = false},
                                 Picture{.name = "390x693",
                                         .width = 390,
                                         .height = 693,
                                         .showing = false,
                                         .button = false}}) {
    SCOPED_TRACE(picture.name);
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = picture.width;
    options.height = picture.height;
    options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                  umbra::ui::Layout::kDesktop);
    options.config.theme_layout =
        opened->feed->SelectLayout("desktop", {}, diagnostics);
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    Present(rig->harness, state);
    rig->harness.Send(umbra::ui::CaptionsChanged{
        .showing = picture.showing, .animate = false, .available = true});
    const RgbaImage image = rig->Render();
    const ControlLayout* const button =
        rig->ui->GetLayout().Find(umbra::ui::ControlId::kCaptions);
    ASSERT_EQ(button != nullptr, picture.button);
    if (button != nullptr) {
      const ControlLayout* const settings =
          rig->ui->GetLayout().Find(umbra::ui::ControlId::kSettings);
      const ControlLayout* const mute =
          rig->ui->GetLayout().Find(umbra::ui::ControlId::kMute);
      ASSERT_NE(settings, nullptr);
      ASSERT_NE(mute, nullptr);
      EXPECT_LT(mute->icon.x, button->icon.x);
      EXPECT_LT(button->icon.x, settings->icon.x);
    }
    testing::ExpectGolden("captions_button_" + std::string(picture.name), image,
                          suffix, ToleranceFor(image));
  }
}

TEST_P(ThemeMatrixTest, HdrPillAtEachViewport) {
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
    SCOPED_TRACE(std::to_string(frame.width) + "x" +
                 std::to_string(frame.height));
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.config = ThemeSettingsPlayer().Config(theme->feed->Settings(),
                                                  umbra::ui::Layout::kDesktop);
    options.config.theme_layout =
        theme->feed->SelectLayout("desktop", {}, diagnostics);
    ASSERT_NE(options.config.theme_layout, nullptr);
    options.ui.theme = theme->feed;
    options.width = frame.width;
    options.height = frame.height;
    std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Playing(rig->harness);
    rig->harness.Send(umbra::ui::CaptionsChanged{
        .showing = true, .animate = false, .available = true});
    rig->harness.Send(umbra::ui::PresentationAvailabilityChanged{
        .mode = umbra::ui::PresentationMode::kPictureInPicture,
        .available = true});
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
    rig->harness.Player().tracks = tracks;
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
    const RgbaImage frame_image = rig->Render();
    const Layout& layout = rig->ui->GetLayout();
    const ControlLayout* pill = layout.Find(umbra::ui::ControlId::kHdr);
    if (frame.width == 960 || frame.height > frame.width) {
      ASSERT_NE(pill, nullptr);
      const ControlLayout* settings =
          layout.Find(umbra::ui::ControlId::kSettings);
      ASSERT_NE(settings, nullptr);
      EXPECT_LT(pill->hit.Centre().x, settings->hit.Centre().x);
      EXPECT_FLOAT_EQ(pill->hit.width - pill->badge.width, 16.0F);
      EXPECT_FLOAT_EQ(pill->hit.height - pill->badge.height, 24.0F);
    } else {
      EXPECT_EQ(pill, nullptr);
    }
    testing::ExpectGolden("hdr_pill_" + std::to_string(frame.width) + "x" +
                              std::to_string(frame.height),
                          frame_image);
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
      testing::ExpectGolden("hdr_pill_sdr_960x540", rig->Render());
      tracks.quality[0].current = false;
      tracks.quality[1].current = true;
      rig->harness.Send(umbra::ui::SetMenu{
          .root = umbra::ui::BuildPlayerMenu(
              tracks, "", {}, false, false, true,
              {.detailed = true, .panel = false, .quality_bars = true})});
      rig->harness.Send(
          umbra::ui::FocusControl{.id = umbra::ui::ControlId::kHdr});
      testing::ExpectGolden("hdr_pill_focus_960x540", rig->Render());
    }
  }
}

TEST_P(ThemeMatrixTest, TheSettingsListFillsThePlayer) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.comet", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  const auto expect =
      [&](const std::string& name, std::int32_t width, std::int32_t height,
          umbra::ui::Layout layout,
          const std::function<void(testing::DriverHarness&)>& prepare) {
        std::vector<umbra::theme::Diagnostic> diagnostics;
        RigOptions options;
        options.width = width;
        options.height = height;
        options.config =
            ThemeSettingsPlayer().Config(opened->feed->Settings(), layout);
        options.config.theme_layout = opened->feed->SelectLayout(
            layout == umbra::ui::Layout::kTv ? "tv" : "desktop", {},
            diagnostics);
        options.ui.theme = opened->feed;
        const std::unique_ptr<Rig> rig = MakeRig(options);
        if (rig == nullptr) {
          return;
        }
        testing::Paused(rig->harness);
        static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
        const bool upright = height > width;
        rig->harness.Send(umbra::ui::SetMenu{
            .root = umbra::ui::BuildPlayerMenu(
                PanelTracks(), "",
                {.picture_in_picture = !upright && width < 620,
                 .mute = upright,
                 .muted = false},
                false, true)});
        rig->harness.Send(
            umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
        prepare(rig->harness);
        static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
        rig->harness.AdvanceMillis(400);
        const RgbaImage image = rig->Render();
        testing::ExpectGolden("menu_list_" + name, image, suffix,
                              ToleranceFor(image));
      };
  const auto opened_menu = [](testing::DriverHarness&) {};
  expect("960x540", 960, 540, umbra::ui::Layout::kDesktop, opened_menu);
  expect("600x338", 600, 338, umbra::ui::Layout::kDesktop, opened_menu);
  expect("400x225", 400, 225, umbra::ui::Layout::kDesktop, opened_menu);
  expect("390x693", 390, 693, umbra::ui::Layout::kDesktop, opened_menu);
  expect("choices", 960, 540, umbra::ui::Layout::kDesktop,
         [](testing::DriverHarness& harness) {
           harness.Send(umbra::ui::MenuNavigate{
               .direction = umbra::ui::Direction::kRight});
         });
  expect("tv", 1920, 1080, umbra::ui::Layout::kTv,
         [](testing::DriverHarness& harness) {
           harness.Send(umbra::ui::MenuNavigate{
               .direction = umbra::ui::Direction::kRight});
         });
}

TEST_P(ThemeMatrixTest, TheSettingsSheetAndDrawerShowEverySection) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const std::vector<std::pair<std::string, std::string>> kinds = {
      {"sheet", "cat.lux.theme.lantern"}, {"drawer", "cat.lux.theme.beam"}};
  for (const auto& [kind, theme] : kinds) {
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
        ThemeRequest{.id = theme, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    const auto expect =
        [&](const std::string& name, std::int32_t width, std::int32_t height,
            umbra::ui::Layout layout,
            const std::function<void(testing::DriverHarness&)>& prepare) {
          std::vector<umbra::theme::Diagnostic> diagnostics;
          RigOptions options;
          options.width = width;
          options.height = height;
          options.config =
              ThemeSettingsPlayer().Config(opened->feed->Settings(), layout);
          options.config.theme_layout = opened->feed->SelectLayout(
              layout == umbra::ui::Layout::kTv ? "tv" : "desktop", {},
              diagnostics);
          options.ui.theme = opened->feed;
          const std::unique_ptr<Rig> rig = MakeRig(options);
          if (rig == nullptr) {
            return;
          }
          testing::Paused(rig->harness);
          static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
          const bool upright = height > width;
          rig->harness.Send(umbra::ui::SetMenu{
              .root = umbra::ui::BuildPlayerMenu(
                  PanelTracks(), "",
                  {.picture_in_picture = !upright && width < 620,
                   .mute = upright,
                   .muted = false,
                   .statistics = width >= 960 || upright},
                  false, true)});
          rig->harness.Send(
              umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
          prepare(rig->harness);
          static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
          rig->harness.AdvanceMillis(400);
          const RgbaImage image = rig->Render();
          std::string golden = "menu_";
          golden.append(kind).append("_").append(name);
          testing::ExpectGolden(golden, image, suffix, ToleranceFor(image));
        };
    const auto opened_menu = [](testing::DriverHarness&) {};
    expect("960x540", 960, 540, umbra::ui::Layout::kDesktop, opened_menu);
    expect("600x338", 600, 338, umbra::ui::Layout::kDesktop, opened_menu);
    expect("400x225", 400, 225, umbra::ui::Layout::kDesktop, opened_menu);
    expect("390x693", 390, 693, umbra::ui::Layout::kDesktop, opened_menu);
    expect("tv", 1920, 1080, umbra::ui::Layout::kTv,
           [](testing::DriverHarness& harness) {
             harness.Send(umbra::ui::MenuNavigate{
                 .direction = umbra::ui::Direction::kRight});
           });
    expect(
        "page", 960, 540, umbra::ui::Layout::kDesktop,
        [](testing::DriverHarness& harness) {
          umbra::ui::TrackCatalogue tracks = PanelTracks();
          tracks.text.push_back({.id = "t-es",
                                 .label = "Español",
                                 .language = "es",
                                 .showing = false});
          harness.Send(umbra::ui::SetMenu{
              .root = umbra::ui::BuildPlayerMenu(tracks, "", {}, false, true)});
          harness.Send(umbra::ui::MenuPick{
              .index = 3, .presented_item = nullptr, .section = std::nullopt});
        });
  }
}

TEST_P(ThemeMatrixTest, TheSettingsPanelShowsValuesAndPages) {
  const SharedState state = ReadSharedState();
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.dawn", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  const auto open = [](testing::DriverHarness& harness) {
    harness.Send(umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(
                                        PanelTracks(), "", {}, false, true)});
    harness.Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
  };
  const auto open_quality = [&open](testing::DriverHarness& harness) {
    open(harness);
    harness.Send(umbra::ui::MenuPick{.index = 0});
  };
  const auto expect =
      [&](const std::string& name, const FrameClass& frame,
          const std::function<void(testing::DriverHarness&)>& prepare,
          std::optional<penumbra::desktop::PixelSize> viewport = std::nullopt) {
        const std::optional<RgbaImage> image = RenderFrame(
            opened->feed, frame, "dark", state, viewport, nullptr, prepare);
        if (image.has_value()) {
          testing::ExpectGolden(name, *image, suffix, ToleranceFor(*image));
        }
      };
  expect("menu_panel_root", kDesktop, open);
  expect("menu_panel_page", kDesktop, open_quality);
  expect("menu_panel_small", kMobile, open_quality);
  expect("menu_panel_compact_mouse", kDesktop, open_quality,
         penumbra::desktop::PixelSize{.width = 400, .height = 225});
  expect("menu_panel_tv", kTv, open_quality);
}

TEST_P(ThemeMatrixTest, TouchSettingsPanel) {
  const SharedState state = ReadSharedState();
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.dawn", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  std::vector<umbra::theme::Diagnostic> diagnostics;
  RigOptions options;
  options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                umbra::ui::Layout::kDesktop);
  options.config.theme_layout =
      opened->feed->SelectLayout("desktop", {}, diagnostics);
  options.ui.theme = opened->feed;
  for (const auto& [width, height] :
       {std::pair{960, 540}, std::pair{700, 394}, std::pair{600, 338},
        std::pair{400, 225}, std::pair{390, 693}}) {
    options.width = width;
    options.height = height;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    Present(rig->harness, state);
    rig->harness.Send(
        umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(
                               PanelTracks(), "", {}, false, true)});
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    const ControlLayout* gear =
        rig->ui->GetLayout().Find(umbra::ui::ControlId::kSettings);
    ASSERT_NE(gear, nullptr);
    const Point point = gear->icon.Centre();
    SDL_Event tap{};
    tap.button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    tap.button.button = SDL_BUTTON_LEFT;
    tap.button.which = SDL_TOUCH_MOUSEID;
    tap.button.clicks = 1;
    tap.button.x = point.x;
    tap.button.y = point.y;
    rig->ui->HandleEvent(tap);
    tap.button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    rig->ui->HandleEvent(tap);
    SDL_Event lift{};
    lift.tfinger.type = SDL_EVENT_FINGER_UP;
    lift.tfinger.x = point.x / static_cast<float>(width);
    lift.tfinger.y = point.y / static_cast<float>(height);
    rig->ui->HandleEvent(lift);
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(400);
    const RgbaImage image = rig->Render();
    const Layout& layout = rig->ui->GetLayout();
    ASSERT_TRUE(rig->harness.Driver().TakeSnapshot()->modes.touch_input);
    ASSERT_TRUE(layout.menu.has_value());
    EXPECT_EQ(layout.MenuCoversChrome(), width < 800);
    testing::ExpectGolden(absl::StrCat("menu_panel_touch_", width, "x", height),
                          image, suffix, ToleranceFor(image));
  }
}

umbra::ui::TrackCatalogue DetailedTracks() {
  umbra::ui::TrackCatalogue tracks;
  std::int32_t number = 0;
  for (const auto& [height, bitrate] :
       {std::pair{360, 500'000}, std::pair{540, 900'000},
        std::pair{720, 1'500'000}, std::pair{1080, 2'600'000},
        std::pair{1440, 3'900'000}, std::pair{2160, 6'600'000}}) {
    for (const umbra::ui::QualityCodec codec :
         {umbra::ui::QualityCodec::kAv1, umbra::ui::QualityCodec::kHevc}) {
      for (const umbra::ui::QualityRange range :
           {umbra::ui::QualityRange::kSdr, umbra::ui::QualityRange::kPq}) {
        tracks.quality.push_back(
            {.id = absl::StrCat("v", number++),
             .label = "",
             .height = height,
             .bitrate_bps = bitrate,
             .width = height * 16 / 9,
             .frame_rate = 30,
             .codec = codec,
             .range = range,
             .playable = true,
             .current = height == 1440 &&
                        codec == umbra::ui::QualityCodec::kAv1 &&
                        range == umbra::ui::QualityRange::kPq});
      }
    }
  }
  return tracks;
}

TEST_P(ThemeMatrixTest, ADetailedPanelDrawsBitRatesCodecsAndBars) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  struct Case {
    std::string name;
    std::string theme;
    std::int32_t width;
    std::int32_t height;
    umbra::ui::Layout layout;
    std::uint32_t page;
    bool bars;
  };
  const std::vector<Case> cases{
      {"bars_960x540", "lumen", 960, 540, umbra::ui::Layout::kDesktop, 0, true},
      {"bars_600x338", "lumen", 600, 338, umbra::ui::Layout::kDesktop, 0, true},
      {"bars_400x225", "lumen", 400, 225, umbra::ui::Layout::kDesktop, 0, true},
      {"bars_390x693", "spectrum", 390, 693, umbra::ui::Layout::kMobile, 0,
       true},
      {"bars_tv", "lumen", 1920, 1080, umbra::ui::Layout::kTv, 0, true},
      {"rows_960x540", "daylight", 960, 540, umbra::ui::Layout::kDesktop, 0,
       false},
      {"picture_960x540", "daylight", 960, 540, umbra::ui::Layout::kDesktop, 1,
       false}};
  for (const Case& wanted : cases) {
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
        .id = "cat.lux.theme." + wanted.theme, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = wanted.width;
    options.height = wanted.height;
    options.config =
        ThemeSettingsPlayer().Config(opened->feed->Settings(), wanted.layout);
    options.config.theme_layout = opened->feed->SelectLayout(
        wanted.layout == umbra::ui::Layout::kTv ? "tv" : "desktop", {},
        diagnostics);
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Paused(rig->harness);
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.Send(umbra::ui::SetMenu{
        .root = umbra::ui::BuildPlayerMenu(
            DetailedTracks(), "", {}, false, true, true,
            {.detailed = true, .panel = true, .quality_bars = wanted.bars})});
    rig->harness.Send(
        umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
    rig->harness.Send(umbra::ui::MenuPick{.index = wanted.page});
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(400);
    const RgbaImage image = rig->Render();
    testing::ExpectGolden("menu_quality_" + wanted.name, image, suffix,
                          ToleranceFor(image));
  }
}

TEST_P(ThemeMatrixTest, ADividedSegmentKeepsItsLineAboveItsCaption) {
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
      .id = "cat.lux.theme.daylight", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  std::vector<umbra::theme::Diagnostic> diagnostics;
  RigOptions options;
  options.width = 960;
  options.height = 540;
  options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                umbra::ui::Layout::kDesktop);
  options.config.theme_layout =
      opened->feed->SelectLayout("desktop", {}, diagnostics);
  options.ui.theme = opened->feed;
  const std::unique_ptr<Rig> rig = MakeRig(options);
  if (rig == nullptr) {
    return;
  }
  testing::Paused(rig->harness);
  static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
  rig->harness.Send(umbra::ui::SetMenu{
      .root = umbra::ui::BuildPlayerMenu(
          DetailedTracks(), "", {}, false, true, true,
          {.detailed = true, .panel = true, .quality_bars = false})});
  rig->harness.Send(umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings});
  rig->harness.Send(umbra::ui::MenuPick{.index = 1});
  static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
  rig->harness.AdvanceMillis(400);
  static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
  ASSERT_TRUE(rig->ui->GetLayout().menu.has_value());
  const std::vector<MenuRowLayout>& rows = rig->ui->GetLayout().menu->rows;
  const auto divided = std::ranges::find_if(
      rows, [](const MenuRowLayout& row) { return row.divider.has_value(); });
  ASSERT_NE(divided, rows.end());
  ASSERT_NE(divided, rows.begin());
  ASSERT_TRUE(divided->caption.has_value());
  EXPECT_FLOAT_EQ(divided->divider->y, std::prev(divided)->hit.Bottom() + 6);
  EXPECT_GT(divided->caption->origin.y - divided->caption->font_size,
            divided->divider->y);
}

TEST_P(ThemeMatrixTest, TheSettingsPanelMoves) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.dawn", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  std::vector<umbra::theme::Diagnostic> diagnostics;
  RigOptions options;
  options.width = 400;
  options.height = 640;
  options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                umbra::ui::Layout::kDesktop);
  options.config.theme_layout =
      opened->feed->SelectLayout("desktop", {}, diagnostics);
  options.ui.theme = opened->feed;
  const std::unique_ptr<Rig> rig = MakeRig(options);
  if (rig == nullptr) {
    return;
  }
  testing::Paused(rig->harness);
  rig->harness.Send(umbra::ui::SetMenu{
      .root = umbra::ui::BuildPlayerMenu(PanelTracks(), "", {}, false, true)});
  const auto expect = [&](const std::string& name, int after_ms) {
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(after_ms);
    const RgbaImage image = rig->Render();
    testing::ExpectGolden("menu_motion_" + name, image, suffix,
                          ToleranceFor(image));
    rig->harness.AdvanceMillis(400);
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
  };
  static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
  rig->harness.AdvanceMillis(400);
  static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
  const auto toggle =
      umbra::ui::Activate{.id = umbra::ui::ControlId::kSettings};
  rig->harness.Send(toggle);
  expect("open", 40);
  rig->harness.Send(umbra::ui::MenuPick{.index = 0});
  expect("page", 30);
  rig->harness.Send(umbra::ui::MenuBack{});
  expect("back", 60);
  rig->harness.Send(toggle);
  expect("close", 60);
}

TEST_P(ThemeMatrixTest, TheRestingProgressBarHasSharpEdges) {
  const SharedState state = ReadSharedState();
  const std::vector<std::pair<FrameClass, penumbra::desktop::PixelSize>>
      windows = {{kDesktop, {.width = 960, .height = 540}},
                 {kDesktop, {.width = 640, .height = 360}},
                 {kDesktop, {.width = 400, .height = 225}},
                 {kDesktop, {.width = 360, .height = 640}},
                 {kMobile, {.width = 640, .height = 360}},
                 {kMobile, {.width = 384, .height = 216}},
                 {kTv, {.width = 1920, .height = 1080}}};
  for (const auto& [frame, window] : windows) {
    std::shared_ptr<penumbra::desktop::testing::OffscreenPresenter> presenter;
    for (const OfficialTheme& theme : OfficialThemes()) {
      SCOPED_TRACE(GoldenName(theme, frame, "dark") + " " +
                   std::to_string(window.width));
      const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
          ThemeRequest{.id = theme.id, .options = {}, .layout = {}});
      ASSERT_TRUE(opened.ok()) << opened.status();
      Rect track;
      const std::optional<RgbaImage> image =
          RenderFrame(opened->feed, frame, "dark", state, window, &track,
                      nullptr, &presenter, nullptr, false);
      if (!image.has_value()) {
        return;
      }
      EXPECT_EQ(BlurredRows(*image, track), 0) << track.y;
    }
  }
}

TEST_P(ThemeMatrixTest, ProgressStatesAndBottomShade) {
  RigOptions options;
  options.width = 960;
  options.height = 540;
  options.config.progress_rest = umbra::ui::ProgressRest::kLine;
  options.config.progress_wake = umbra::ui::ProgressWake::kHover;
  options.config.progress_style =
      umbra::ui::ProgressStyle{.rest_height_px = 4,
                               .awake_height_px = 8,
                               .rest_opacity = 0,
                               .near_opacity = 0.2,
                               .show_buffered = false};
  options.config.bottom_shade = umbra::ui::BottomShade{.height = 0.42,
                                                       .rest_strength = 0.85,
                                                       .near_strength = 1,
                                                       .smallest_height = 0.6};
  const std::unique_ptr<Rig> rig = MakeRig(options);
  if (rig == nullptr) {
    return;
  }
  SharedState state;
  state.duration_us = 54'800'000;
  state.position_us = state.duration_us / 2;
  state.buffered_us = 3 * state.duration_us / 4;
  state.volume = 0.8;
  Present(rig->harness, state);
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const auto expect = [&](const std::string& name) {
    const RgbaImage image = rig->Render();
    testing::ExpectGolden(name, image, suffix, ToleranceFor(image));
  };
  const auto move = [&](Point position) {
    SDL_MouseMotionEvent motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.x = position.x;
    motion.y = position.y;
    SDL_Event event{};
    std::memcpy(&event, &motion, sizeof(motion));
    static_cast<void>(rig->ui->HandleEvent(event));
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(250);
  };
  expect("progress_shade_rest");
  move(Point{480, 410});
  expect("progress_shade_near");
  const ControlLayout* seek =
      rig->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
  ASSERT_NE(seek, nullptr);
  move(Point{seek->track.x + (seek->track.width * 0.6F),
             seek->track.Centre().y});
  expect("progress_shade_awake");
}

TEST_P(ThemeMatrixTest, AdDotsLeaveRoundGapsInTheTrack) {
  RigOptions options;
  options.width = 960;
  options.height = 540;
  options.config.progress_wake = umbra::ui::ProgressWake::kHover;
  options.config.progress_knob = umbra::ui::ProgressKnob::kAwake;
  options.config.progress_style =
      umbra::ui::ProgressStyle{.rest_height_px = 4,
                               .awake_height_px = 8,
                               .rest_opacity = 0.22,
                               .near_opacity = 0.22,
                               .show_buffered = false};
  options.config.ad_marks = umbra::ui::AdMarks::kDot;
  const std::unique_ptr<Rig> rig = MakeRig(options);
  if (rig == nullptr) {
    return;
  }
  SharedState state;
  state.duration_us = 54'800'000;
  state.position_us = state.duration_us / 2;
  state.volume = 0.8;
  Present(rig->harness, state);
  const auto at = [&](double fraction, bool played) {
    return umbra::ui::AdTimelineMarker{
        .start_us = static_cast<std::int64_t>(
            static_cast<double>(state.duration_us) * fraction),
        .style = umbra::ui::AdMarkerStyle::kHighlight,
        .played = played};
  };
  rig->harness.Send(umbra::ui::AdMarkersChanged{
      {at(0.2, true), at(0.52, false), at(0.8, false)}});
  static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
  rig->harness.AdvanceMillis(250);
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const RgbaImage image = rig->Render();
  testing::ExpectGolden("progress_ad_dots", image, suffix, ToleranceFor(image));
}

TEST_P(ThemeMatrixTest, ChaptersCutTheBarAndTheAdBarFollowsTheAd) {
  const SharedState state = ReadSharedState();
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  for (const std::string name : {"spectrum", "lantern"}) {
    SCOPED_TRACE(name);
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
        .id = "cat.lux.theme." + name, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    ASSERT_FALSE(opened->fell_back);
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = 960;
    options.height = 540;
    options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                  umbra::ui::Layout::kDesktop);
    options.config.theme_layout =
        opened->feed->SelectLayout("desktop", {}, diagnostics);
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    Present(rig->harness, state);
    const auto at = [&state](double fraction) {
      return static_cast<std::int64_t>(static_cast<double>(state.duration_us) *
                                       fraction);
    };
    rig->harness.Send(umbra::ui::ChaptersChanged{
        .chapters = {
            {.start_us = 0, .end_us = at(0.24), .title = "One"},
            {.start_us = at(0.24), .end_us = at(0.49), .title = "Two"},
            {.start_us = at(0.49), .end_us = at(0.76), .title = "Three"},
            {.start_us = at(0.76), .end_us = state.duration_us, .title = ""}}});
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(250);
    const RgbaImage chapters = rig->Render();
    testing::ExpectGolden("chapters_" + name, chapters, suffix,
                          ToleranceFor(chapters));
    rig->harness.Send(
        umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                  .skippable = true,
                                  .countdown_seconds = 4,
                                  .pod_index = 1,
                                  .pod_size = 2,
                                  .click_through = true});
    rig->harness.Send(umbra::ui::AdPlaybackStarted{});
    rig->harness.Send(umbra::ui::AdProgressChanged{.position_us = 6'000'000,
                                                   .duration_us = 15'000'000});
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(0);
    const RgbaImage ad = rig->Render();
    ASSERT_TRUE(rig->ui->GetLayout().ad_track.has_value());
    testing::ExpectGolden("ad_bar_" + name, ad, suffix, ToleranceFor(ad));
  }
}

TEST_P(ThemeMatrixTest, ErrorsAndNoticesFollowTheMenuStyle) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  struct Picture {
    std::string theme;
    int width = 0;
    int height = 0;
    bool notice_only = false;
  };
  const std::array<Picture, 10> pictures = {
      {{.theme = "lumen", .width = 960, .height = 540, .notice_only = false},
       {.theme = "lantern", .width = 960, .height = 540, .notice_only = false},
       {.theme = "beam", .width = 960, .height = 540, .notice_only = false},
       {.theme = "comet", .width = 960, .height = 540, .notice_only = false},
       {.theme = "beam", .width = 390, .height = 693, .notice_only = false},
       {.theme = "comet", .width = 600, .height = 338, .notice_only = false},
       {.theme = "lantern", .width = 400, .height = 225, .notice_only = false},
       {.theme = "comet", .width = 400, .height = 225, .notice_only = true},
       {.theme = "comet", .width = 390, .height = 693, .notice_only = true},
       {.theme = "comet", .width = 330, .height = 587, .notice_only = true}}};
  for (const Picture& picture : pictures) {
    for (const bool failed : {true, false}) {
      if (failed && picture.notice_only) {
        continue;
      }
      const std::string name = std::string(failed ? "error_" : "notice_") +
                               picture.theme + "_" +
                               std::to_string(picture.width);
      SCOPED_TRACE(name);
      const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
          .id = "cat.lux.theme." + picture.theme, .options = {}, .layout = {}});
      ASSERT_TRUE(opened.ok()) << opened.status();
      std::vector<umbra::theme::Diagnostic> diagnostics;
      RigOptions options;
      options.width = picture.width;
      options.height = picture.height;
      options.config = ThemeSettingsPlayer().Config(
          opened->feed->Settings(), umbra::ui::Layout::kDesktop);
      options.config.theme_layout =
          opened->feed->SelectLayout("desktop", {}, diagnostics);
      options.ui.theme = opened->feed;
      const std::unique_ptr<Rig> rig = MakeRig(options);
      if (rig == nullptr) {
        return;
      }
      if (failed) {
        testing::Failed(rig->harness);
      } else {
        testing::Noticed(rig->harness);
      }
      static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
      rig->harness.AdvanceMillis(250);
      const RgbaImage image = rig->Render();
      testing::ExpectGolden(name, image, suffix, ToleranceFor(image));
    }
  }
}

TEST_P(ThemeMatrixTest, ALostConnectionFollowsTheMenuStyle) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  struct Picture {
    std::string theme;
    int width = 0;
    int height = 0;
    bool show_notice = true;
  };
  const std::array<Picture, 8> pictures = {
      {{.theme = "lumen", .width = 960, .height = 540, .show_notice = true},
       {.theme = "lumen", .width = 390, .height = 693, .show_notice = true},
       {.theme = "lantern", .width = 960, .height = 540, .show_notice = false},
       {.theme = "lantern", .width = 600, .height = 338, .show_notice = true},
       {.theme = "lantern", .width = 400, .height = 225, .show_notice = true},
       {.theme = "lantern", .width = 390, .height = 693, .show_notice = false},
       {.theme = "comet", .width = 960, .height = 540, .show_notice = true},
       {.theme = "beam", .width = 330, .height = 186, .show_notice = true}}};
  for (const Picture& picture : pictures) {
    for (const bool waiting : {true, false}) {
      if (!waiting && !picture.show_notice) {
        continue;
      }
      const std::string name =
          std::string(waiting ? "reconnecting_" : "connection_lost_") +
          picture.theme + "_" + std::to_string(picture.width);
      SCOPED_TRACE(name);
      const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
          .id = "cat.lux.theme." + picture.theme, .options = {}, .layout = {}});
      ASSERT_TRUE(opened.ok()) << opened.status();
      std::vector<umbra::theme::Diagnostic> diagnostics;
      RigOptions options;
      options.width = picture.width;
      options.height = picture.height;
      options.config = ThemeSettingsPlayer().Config(
          opened->feed->Settings(), umbra::ui::Layout::kDesktop);
      options.config.theme_layout =
          opened->feed->SelectLayout("desktop", {}, diagnostics);
      options.ui.theme = opened->feed;
      const std::unique_ptr<Rig> rig = MakeRig(options);
      if (rig == nullptr) {
        return;
      }
      if (waiting) {
        testing::Reconnecting(rig->harness);
      } else {
        testing::LostConnection(rig->harness);
      }
      static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
      rig->harness.AdvanceMillis(250);
      const RgbaImage image = rig->Render();
      testing::ExpectGolden(name, image, suffix, ToleranceFor(image));
    }
  }
}

void ExpectDetailsFit(const ErrorLayout& error, Size viewport) {
  ASSERT_TRUE(error.details.has_value());
  EXPECT_FALSE(error.details->labels.empty());
  for (const std::vector<TextBlock>* texts :
       {&error.details->labels, &error.details->values}) {
    for (const TextBlock& text : *texts) {
      const float right =
          text.origin.x + (text.shaped.advance * text.font_size);
      EXPECT_GE(text.origin.x, 0) << text.text;
      EXPECT_LE(right, viewport.width + 0.5F) << text.text;
      EXPECT_GE(text.origin.y - text.font_size, 0) << text.text;
      EXPECT_LE(text.origin.y, viewport.height) << text.text;
      for (const ErrorButton& button : error.buttons) {
        const bool across =
            text.origin.x < button.hit.Right() && right > button.hit.x;
        const bool down =
            text.origin.y - (text.font_size / 2) > button.hit.y &&
            text.origin.y - (text.font_size / 2) < button.hit.Bottom();
        EXPECT_FALSE(across && down) << text.text;
      }
    }
  }
}

TEST_P(ThemeMatrixTest, ErrorDetailsFollowTheMenuStyle) {
  const umbra::base::UrlRedactor redactor;
  const absl::Status status = umbra::base::MakeError(
      umbra::base::ErrorCode::kNetworkServerError, redactor,
      {{"url",
        "https://alice:hunter2@cdn.example.com/private/master.m3u8"
        "?token=topsecret#frag"},
       {"http_status", "503"},
       {"attempts", "3"},
       {"attempt_limit", "3"}});
  const auto detail = umbra::base::GetErrorDetail(status);
  ASSERT_TRUE(detail.ok());
  ASSERT_TRUE(detail->has_value());
  const umbra::ui::ErrorFacts facts = umbra::ui::ErrorFactsOf(**detail);
  constexpr std::array<std::string_view, 7> secrets = {
      "alice", "hunter2", "private", "master", "token", "topsecret", "frag"};
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  struct Picture {
    std::string theme;
    int width = 0;
    int height = 0;
  };
  const std::array<Picture, 8> pictures = {
      {{.theme = "lumen", .width = 960, .height = 540},
       {.theme = "lantern", .width = 960, .height = 540},
       {.theme = "beam", .width = 960, .height = 540},
       {.theme = "comet", .width = 960, .height = 540},
       {.theme = "lumen", .width = 600, .height = 338},
       {.theme = "comet", .width = 600, .height = 338},
       {.theme = "lantern", .width = 400, .height = 225},
       {.theme = "beam", .width = 390, .height = 693}}};
  for (const Picture& picture : pictures) {
    const std::string name =
        "error_details_" + picture.theme + "_" + std::to_string(picture.width);
    SCOPED_TRACE(name);
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
        .id = "cat.lux.theme." + picture.theme, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = picture.width;
    options.height = picture.height;
    options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                  umbra::ui::Layout::kDesktop);
    options.config.theme_layout =
        opened->feed->SelectLayout("desktop", {}, diagnostics);
    options.config.error_details = true;
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Start(rig->harness);
    rig->harness.Send(umbra::ui::PlaybackFailed{
        .code = umbra::base::ErrorCode::kNetworkServerError, .facts = facts});
    static_cast<void>(rig->Render());
    const Size viewport{static_cast<float>(picture.width),
                        static_cast<float>(picture.height)};
    ASSERT_TRUE(rig->ui->GetLayout().error.has_value());
    EXPECT_EQ(rig->ui->GetLayout().error->copy_text, "LUX-1010");
    rig->harness.Send(umbra::ui::Intent{umbra::ui::ToggleErrorDetails{}});
    static_cast<void>(rig->ui->Frame(rig->harness.NowMicros()));
    rig->harness.AdvanceMillis(250);
    const RgbaImage image = rig->Render();
    const ErrorLayout& error = *rig->ui->GetLayout().error;
    ExpectDetailsFit(error, viewport);
    EXPECT_TRUE(error.copy_text.starts_with("LUX-1010\nError: "))
        << error.copy_text;
    EXPECT_NE(error.copy_text.find("\nServer: cdn.example.com"),
              std::string::npos);
    EXPECT_NE(error.copy_text.find("\nAttempts: 3 of 3"), std::string::npos);
    ASSERT_TRUE(error.details.has_value());
    for (const std::string_view secret : secrets) {
      EXPECT_EQ(error.copy_text.find(secret), std::string::npos) << secret;
      for (const std::string& row : error.details->rows) {
        EXPECT_EQ(row.find(secret), std::string::npos) << secret;
      }
    }
    testing::ExpectGolden(name, image, suffix, ToleranceFor(image));

    SDL_Event escape{};
    escape.type = SDL_EVENT_KEY_DOWN;
    escape.key.key = SDLK_ESCAPE;
    rig->ui->HandleEvent(escape);
    static_cast<void>(rig->Render());
    ASSERT_TRUE(rig->ui->GetLayout().error->details.has_value());
    EXPECT_FALSE(rig->ui->GetLayout().error->details->open);
  }
}

TEST_P(ThemeMatrixTest, TheSeekLineShowsWhereYouPoint) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  constexpr std::array<std::string_view, 3> kThemes = {"dawn", "lantern",
                                                       "daylight"};
  for (const std::string_view theme : kThemes) {
    SCOPED_TRACE(theme);
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
        ThemeRequest{.id = "cat.lux.theme." + std::string(theme),
                     .options = {},
                     .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = 600;
    options.height = 338;
    options.config =
        ThemeSettingsPlayer().Config(opened->feed->Settings(), kDesktop.layout);
    options.config.theme_layout =
        opened->feed->SelectLayout(std::string(kDesktop.name), {}, diagnostics);
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Start(rig->harness);
    rig->harness.Send(umbra::ui::SeekToFraction{.fraction = 0.5});
    static_cast<void>(rig->Render());
    const ControlLayout* seek =
        rig->ui->GetLayout().Find(umbra::ui::ControlId::kSeekBar);
    ASSERT_NE(seek, nullptr);
    const Rect track = seek->track;
    const auto point = [&](float fraction, const std::string& name) {
      SDL_MouseMotionEvent motion{};
      motion.type = SDL_EVENT_MOUSE_MOTION;
      motion.x = track.x + (track.width * fraction);
      motion.y = track.Centre().y;
      SDL_Event event{};
      std::memcpy(&event, &motion, sizeof(motion));
      static_cast<void>(rig->ui->HandleEvent(event));
      static_cast<void>(rig->Render());
      rig->harness.AdvanceMillis(400);
      const RgbaImage image = rig->Render();
      testing::ExpectGolden(name, image, suffix, ToleranceFor(image));
    };
    point(0.8F, "point_ahead_" + std::string(theme));
    point(0.2F, "point_behind_" + std::string(theme));
  }
}

TEST_P(ThemeMatrixTest, TheVolumeLineShowsWhereYouPoint) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  constexpr std::array<std::string_view, 3> kThemes = {"dawn", "lantern",
                                                       "daylight"};
  constexpr std::array<penumbra::desktop::PixelSize, 4> kSizes = {
      penumbra::desktop::PixelSize{.width = 960, .height = 540},
      penumbra::desktop::PixelSize{.width = 600, .height = 338},
      penumbra::desktop::PixelSize{.width = 400, .height = 225},
      penumbra::desktop::PixelSize{.width = 390, .height = 693}};
  for (const std::string_view theme : kThemes) {
    SCOPED_TRACE(theme);
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(
        ThemeRequest{.id = "cat.lux.theme." + std::string(theme),
                     .options = {},
                     .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    std::vector<umbra::theme::Diagnostic> diagnostics;
    for (const auto& size : kSizes) {
      const std::string dimensions =
          std::to_string(size.width) + "x" + std::to_string(size.height);
      SCOPED_TRACE(dimensions);
      RigOptions options;
      options.width = size.width;
      options.height = size.height;
      options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                    kDesktop.layout);
      options.config.theme_layout = opened->feed->SelectLayout(
          std::string(kDesktop.name), {}, diagnostics);
      options.ui.theme = opened->feed;
      const std::unique_ptr<Rig> rig = MakeRig(options);
      if (rig == nullptr) {
        return;
      }
      testing::Start(rig->harness);
      rig->harness.Send(
          umbra::ui::VolumeChanged{.volume = 0.5, .muted = false});
      static_cast<void>(rig->Render());
      const ControlLayout* speaker =
          rig->ui->GetLayout().Find(umbra::ui::ControlId::kMute);
      if (speaker != nullptr) {
        SDL_Event hover{};
        hover.type = SDL_EVENT_MOUSE_MOTION;
        hover.motion.x = speaker->hit.Centre().x;
        hover.motion.y = speaker->hit.Centre().y;
        static_cast<void>(rig->ui->HandleEvent(hover));
        static_cast<void>(rig->Render());
      }
      rig->harness.AdvanceMillis(400);
      static_cast<void>(rig->Render());
      const ControlLayout* volume =
          rig->ui->GetLayout().Find(umbra::ui::ControlId::kVolume);
      if (size.width == 390 && size.height == 693 && volume == nullptr) {
        const RgbaImage image = rig->Render();
        testing::ExpectGolden(
            "volume_point_unavailable_" + std::string(theme) + "_" + dimensions,
            image, suffix, ToleranceFor(image));
        continue;
      }
      ASSERT_NE(volume, nullptr);
      const Rect track = volume->track;
      const bool vertical = volume->vertical;
      const bool rtl = volume->rtl;
      const auto point = [&](float fraction, const std::string& name) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.x = vertical
                             ? track.Centre().x
                             : track.FromStart(track.width * fraction, 0, rtl);
        event.motion.y = vertical ? track.Bottom() - (track.height * fraction)
                                  : track.Centre().y;
        static_cast<void>(rig->ui->HandleEvent(event));
        static_cast<void>(rig->Render());
        rig->harness.AdvanceMillis(400);
        const RgbaImage image = rig->Render();
        testing::ExpectGolden(name, image, suffix, ToleranceFor(image));
      };
      point(0.8F,
            "volume_point_ahead_" + std::string(theme) + "_" + dimensions);
      point(0.2F,
            "volume_point_behind_" + std::string(theme) + "_" + dimensions);
    }
  }
}

TEST_P(ThemeMatrixTest, TheSkipFeedbackFollowsTheTheme) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  struct Picture {
    std::string theme;
    int width = 0;
    int height = 0;
    FrameClass frame;
    int steps = 0;
  };
  const std::array<Picture, 9> pictures = {{{.theme = "dawn",
                                             .width = 960,
                                             .height = 540,
                                             .frame = kDesktop,
                                             .steps = 1},
                                            {.theme = "comet",
                                             .width = 960,
                                             .height = 540,
                                             .frame = kDesktop,
                                             .steps = -1},
                                            {.theme = "lantern",
                                             .width = 960,
                                             .height = 540,
                                             .frame = kDesktop,
                                             .steps = 1},
                                            {.theme = "daylight",
                                             .width = 600,
                                             .height = 338,
                                             .frame = kDesktop,
                                             .steps = -1},
                                            {.theme = "beam",
                                             .width = 600,
                                             .height = 338,
                                             .frame = kDesktop,
                                             .steps = 1},
                                            {.theme = "dawn",
                                             .width = 400,
                                             .height = 225,
                                             .frame = kDesktop,
                                             .steps = -1},
                                            {.theme = "comet",
                                             .width = 400,
                                             .height = 225,
                                             .frame = kDesktop,
                                             .steps = 1},
                                            {.theme = "dawn",
                                             .width = 390,
                                             .height = 693,
                                             .frame = kMobile,
                                             .steps = 1},
                                            {.theme = "comet",
                                             .width = 390,
                                             .height = 693,
                                             .frame = kMobile,
                                             .steps = -1}}};
  for (const Picture& picture : pictures) {
    const std::string name = "skip_" + picture.theme + "_" +
                             std::to_string(picture.width) + "x" +
                             std::to_string(picture.height);
    SCOPED_TRACE(name);
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
        .id = "cat.lux.theme." + picture.theme, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = picture.width;
    options.height = picture.height;
    options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                  picture.frame.layout);
    options.config.theme_layout = opened->feed->SelectLayout(
        std::string(picture.frame.name), {}, diagnostics);
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Start(rig->harness);
    rig->harness.Send(umbra::ui::SeekToFraction{.fraction = 0.5});
    static_cast<void>(rig->Render());
    rig->harness.Send(umbra::ui::SeekSteps{.steps = picture.steps});
    rig->harness.Send(umbra::ui::SeekSteps{.steps = picture.steps});
    static_cast<void>(rig->Render());
    rig->harness.AdvanceMillis(400);
    const RgbaImage image = rig->Render();
    testing::ExpectGolden(name, image, suffix, ToleranceFor(image));
  }
}

TEST_P(ThemeMatrixTest, PluginPanelSummaryAndActionsFitThePlayer) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  const auto opened = OpenDesktopTheme(
      ThemeRequest{.id = "cat.lux.theme.dawn", .options = {}, .layout = {}});
  ASSERT_TRUE(opened.ok()) << opened.status();
  const auto node = [](std::string label, umbra::ui::MenuItemKind kind) {
    umbra::ui::MenuNode item;
    item.id = label;
    item.label_key = "menu.literal";
    item.label_args = {{.name = "text", .value = std::move(label)}};
    item.kind = kind;
    return item;
  };
  auto page = node("Chapters", umbra::ui::MenuItemKind::kSubmenu);
  page.body = "Pick a chapter to continue watching.";
  page.percentage = 87;
  auto previous = node("Previous chapter", umbra::ui::MenuItemKind::kChoice);
  previous.answer = umbra::ui::MenuAnswerState::kWrong;
  previous.disabled = true;
  auto next = node("Continue", umbra::ui::MenuItemKind::kChoice);
  next.action = true;
  page.children = {std::move(previous), std::move(next)};
  const auto root =
      std::make_shared<const umbra::ui::MenuNode>(std::move(page));
  constexpr std::array<std::pair<int, int>, 4> sizes{
      {{960, 540}, {600, 338}, {400, 225}, {390, 693}}};
  for (const auto& [width, height] : sizes) {
    const FrameClass& frame = width < height ? kMobile : kDesktop;
    const std::string name = "plugin_panel_dawn_" + std::to_string(width) +
                             "x" + std::to_string(height);
    SCOPED_TRACE(name);
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = width;
    options.height = height;
    options.config =
        ThemeSettingsPlayer().Config(opened->feed->Settings(), frame.layout);
    options.config.theme_layout =
        opened->feed->SelectLayout(std::string(frame.name), {}, diagnostics);
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Paused(rig->harness);
    static_cast<void>(rig->Render());
    rig->harness.Send(umbra::ui::OpenPluginPanel{.root = root});
    static_cast<void>(rig->Render());
    rig->harness.AdvanceMillis(400);
    const RgbaImage image = rig->Render();
    ASSERT_TRUE(rig->ui->GetLayout().menu.has_value());
    testing::ExpectGolden(name, image, suffix, ToleranceFor(image));

    auto long_page = std::make_shared<umbra::ui::MenuNode>(*root);
    for (int line = 0; line < 64; ++line) {
      long_page->body += " More information about the available chapters.";
    }
    rig->harness.Send(umbra::ui::OpenPluginPanel{.root = long_page});
    rig->harness.Send(
        umbra::ui::MenuNavigate{.direction = umbra::ui::Direction::kDown});
    static_cast<void>(rig->Render());
    const auto& menu = rig->ui->GetLayout().menu;
    ASSERT_TRUE(menu.has_value());
    const auto action = std::ranges::find_if(menu->rows, [](const auto& row) {
      return row.action && !row.hit.Empty();
    });
    ASSERT_NE(action, menu->rows.end());
    EXPECT_LE(action->hit.Bottom(), static_cast<float>(height));
  }
}

TEST_P(ThemeMatrixTest, TheUpNextCardFollowsTheMenuStyle) {
  const std::string suffix =
      GetParam() == penumbra::desktop::testing::PresenterBackend::kSdlGpu
          ? ""
          : "_" + penumbra::desktop::testing::BackendName(GetParam());
  struct Picture {
    std::string theme;
    int width = 0;
    int height = 0;
    FrameClass frame;
  };
  const std::array<Picture, 11> pictures = {
      {{.theme = "lantern", .width = 960, .height = 540, .frame = kDesktop},
       {.theme = "beam", .width = 960, .height = 540, .frame = kDesktop},
       {.theme = "comet", .width = 960, .height = 540, .frame = kDesktop},
       {.theme = "beam", .width = 600, .height = 338, .frame = kDesktop},
       {.theme = "comet", .width = 600, .height = 338, .frame = kDesktop},
       {.theme = "comet", .width = 400, .height = 225, .frame = kDesktop},
       {.theme = "comet", .width = 390, .height = 693, .frame = kMobile},
       {.theme = "lantern", .width = 600, .height = 900, .frame = kDesktop},
       {.theme = "beam", .width = 600, .height = 900, .frame = kDesktop},
       {.theme = "lantern", .width = 960, .height = 540, .frame = kTv},
       {.theme = "comet", .width = 960, .height = 540, .frame = kTv}}};
  for (const Picture& picture : pictures) {
    const std::string name = "up_next_" + picture.theme + "_" +
                             std::string(picture.frame.name) + "_" +
                             std::to_string(picture.width) + "x" +
                             std::to_string(picture.height);
    SCOPED_TRACE(name);
    const absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{
        .id = "cat.lux.theme." + picture.theme, .options = {}, .layout = {}});
    ASSERT_TRUE(opened.ok()) << opened.status();
    std::vector<umbra::theme::Diagnostic> diagnostics;
    RigOptions options;
    options.width = picture.width;
    options.height = picture.height;
    options.config = ThemeSettingsPlayer().Config(opened->feed->Settings(),
                                                  picture.frame.layout);
    options.config.theme_layout = opened->feed->SelectLayout(
        std::string(picture.frame.name), {}, diagnostics);
    options.ui.theme = opened->feed;
    const std::unique_ptr<Rig> rig = MakeRig(options);
    if (rig == nullptr) {
      return;
    }
    testing::Start(rig->harness);
    rig->ui->SetNextVideo(testing::NextCard());
    rig->harness.Send(umbra::ui::ReportUpNext{.available = true});
    rig->harness.Send(umbra::ui::PlaybackEnded{});
    static_cast<void>(rig->Render());
    rig->harness.AdvanceMillis(3000);
    const RgbaImage image = rig->Render();
    ASSERT_TRUE(rig->ui->GetLayout().up_next.has_value());
    testing::ExpectGolden(name, image, suffix, ToleranceFor(image));
  }
}

TEST_P(ThemeMatrixTest, OneChangedColourTokenFailsEveryFrameOfItsTheme) {
  const SharedState state = ReadSharedState();
  const std::vector<OfficialTheme> themes = OfficialThemes();
  ASSERT_FALSE(themes.empty());
  const OfficialTheme& theme = themes.front();
  const std::optional<std::string> bundle = testing::ReadFile(
      std::string(LUX_UI_THEME_DIR) + "/" + theme.path + ".lux");
  ASSERT_TRUE(bundle.has_value());
  for (const FrameClass& frame : kFrameClasses) {
    for (const std::string& scheme : theme.schemes) {
      const std::string name = GoldenName(theme, frame, scheme);
      SCOPED_TRACE(name);
      for (const bool changed : {false, true}) {
        umbra::theme::Selection selection;
        if (changed) {
          selection.token_overrides["player.seekbar.played"] = R"("#ff00ff")";
        }
        std::vector<umbra::theme::Diagnostic> diagnostics;
        const std::shared_ptr<umbra::theme::ThemeFeed> feed =
            umbra::theme::LoadThemeBundle(*bundle,
                                          umbra::theme::EmbeddedContract(),
                                          selection, diagnostics);
        ASSERT_NE(feed, nullptr);
        const std::optional<RgbaImage> image =
            RenderFrame(feed, frame, scheme, state);
        if (!image.has_value()) {
          return;
        }
        const testing::GoldenComparison outcome = testing::CompareGolden(
            name, *image,
            name + (changed ? "_changed_" : "_runtime_") +
                penumbra::desktop::testing::BackendName(GetParam()),
            ToleranceFor(*image));
        ASSERT_TRUE(outcome.loaded);
        EXPECT_EQ(outcome.within, !changed);
      }
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    Presenters, ThemeMatrixTest,
    ::testing::ValuesIn(penumbra::desktop::testing::AvailableBackends()),
    [](const ::testing::TestParamInfo<
        penumbra::desktop::testing::PresenterBackend>& info) {
      return penumbra::desktop::testing::BackendName(info.param);
    });

TEST(ThemeMatrixCoverageTest, GoldensMatchTheOfficialThemesExactly) {
  const SharedState state = ReadSharedState();
  ASSERT_EQ(state.schemes.size(), 2U);
  EXPECT_EQ((std::set<std::string>{state.schemes.begin(), state.schemes.end()}),
            (std::set<std::string>{"dark", "light"}));
  std::vector<umbra::theme::Diagnostic> diagnostics;
  umbra::theme::ThemeLibrary library;
  ASSERT_TRUE(library.AddEmbedded(umbra::theme::EmbeddedThemes(), diagnostics));
  std::set<std::string> embedded;
  for (const umbra::theme::ThemeInfo& info : library.Themes()) {
    embedded.insert(info.id);
  }
  std::set<std::string> official;
  std::set<std::string> expected;
  for (const OfficialTheme& theme : OfficialThemes()) {
    official.insert(theme.id);
    for (const FrameClass& frame : kFrameClasses) {
      for (const std::string& scheme : theme.schemes) {
        EXPECT_NE(std::ranges::find(state.schemes, scheme), state.schemes.end())
            << theme.id;
        expected.insert(GoldenName(theme, frame, scheme) + ".png");
      }
    }
  }
  EXPECT_EQ(official, embedded);
  std::set<std::string> committed;
  for (const std::filesystem::directory_entry& entry :
       std::filesystem::directory_iterator(LUX_UI_GOLDEN_DIR)) {
    const std::string name = entry.path().filename().string();
    if (name.starts_with("theme_")) {
      committed.insert(name);
    }
  }
  EXPECT_EQ(committed, expected);
}
}
}
