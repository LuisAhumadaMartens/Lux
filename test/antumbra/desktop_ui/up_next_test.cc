#include "lux/desktop_ui/up_next.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_touch.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "harness.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/input_translator.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/text_wrap.h"
#include "scenarios.h"
#include "theme_fixture.h"
#include "umbra/ui/effect.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;

const TextShaper& Shaper() {
  static const std::unique_ptr<TextShaper> shaper =
      *TextShaper::Create(EmbeddedFontData());
  return *shaper;
}

class UpNextTest : public ::testing::Test {
 protected:
  void Start(const umbra::ui::UiConfig& config = {}) {
    umbra::ui::UiConfig themed = config;
    themed.theme_layout = testing::DefaultTheme().layout;
    harness_ = std::make_unique<umbra::ui::Harness>(themed);
  }

  void Finish(bool next = true) {
    if (harness_ == nullptr) {
      Start();
    }
    testing::Start(*harness_);
    harness_->Send(umbra::ui::ReportUpNext{.available = next});
    harness_->Send(umbra::ui::PlaybackEnded{});
    harness_->ClearEffects();
  }

  void FinishLive() {
    Start();
    harness_->Send(umbra::ui::LoadStarted{});
    harness_->Send(umbra::ui::DurationChanged{.duration_us = 0, .live = true});
    harness_->Send(umbra::ui::SeekableChanged{.start_us = 0, .end_us = 0});
    harness_->Send(umbra::ui::CanPlay{});
    harness_->Send(umbra::ui::TogglePlay{});
    harness_->Send(umbra::ui::PlaybackStarted{});
    harness_->Send(umbra::ui::PlaybackEnded{});
  }

  const Layout& Compute(Size viewport) {
    if (const auto taken = harness_->Snapshot()) {
      snapshot_ = taken;
    }
    LayoutInput input;
    input.viewport = viewport;
    input.view_model = snapshot_.get();
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.volume_touch = touch_;
    input.next_video = next_ ? &*next_ : nullptr;
    layout_ = ComputeLayout(input);
    return layout_;
  }

  DrawList Paint(float progress, float entered = 1.0F) {
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout_;
    input.style = &style_;
    input.shaper = &Shaper();
    input.catalogue = &catalogue_;
    input.viewport = layout_.viewport;
    input.chrome_alpha = snapshot_->modes.chrome_visible ? 1.0F : 0.0F;
    input.up_next_progress = progress;
    input.ending_alpha = entered;
    return Compose(input);
  }

  void Click(Point point, bool chrome_visible, SDL_MouseID device = 1) {
    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.button = SDL_BUTTON_LEFT;
    button.button.which = device;
    button.button.clicks = 1;
    button.button.x = point.x;
    button.button.y = point.y;
    InputTranslator translator;
    std::vector<umbra::ui::Input> inputs =
        translator.Translate(button, layout_, chrome_visible);
    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    std::vector<umbra::ui::Input> released =
        translator.Translate(button, layout_, chrome_visible);
    if (device == SDL_TOUCH_MOUSEID) {
      SDL_Event lifted{};
      lifted.type = SDL_EVENT_FINGER_UP;
      lifted.tfinger.x = point.x / layout_.viewport.width;
      lifted.tfinger.y = point.y / layout_.viewport.height;
      released = translator.Translate(lifted, layout_, chrome_visible);
    }
    inputs.insert(inputs.end(), released.begin(), released.end());
    for (const umbra::ui::Input& input : inputs) {
      harness_->Send(input);
    }
  }

  template <typename Effect>
  [[nodiscard]] bool Emitted() const {
    return std::ranges::any_of(
        harness_->Effects(), [](const umbra::ui::SequencedEffect& sequenced) {
          return std::holds_alternative<Effect>(sequenced.effect);
        });
  }

  std::unique_ptr<umbra::ui::Harness> harness_;
  std::shared_ptr<const umbra::ui::ViewModel> snapshot_;
  Style style_ = testing::ThemeStyle();
  StringCatalogue catalogue_{Locale::kEnglish};
  std::optional<NextVideoCard> next_ = NextVideoCard{.title = "Chile",
                                                     .duration_us = 754'000'000,
                                                     .poster = nullptr,
                                                     .drawer_poster = nullptr};
  bool touch_ = false;
  Layout layout_;
};

TEST_F(UpNextTest, AFullPlayerShowsThePanelAboveTheBar) {
  Finish();
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  const UpNextLayout& card = *layout.up_next;
  EXPECT_TRUE(card.panel);
  EXPECT_FLOAT_EQ(card.card.width, 300);
  EXPECT_FLOAT_EQ(card.card.Right(), 944);
  EXPECT_FLOAT_EQ(card.card.Bottom(), 540 - (2 * style_.target) - style_.large);
  EXPECT_FLOAT_EQ(card.art.width, 112);
  EXPECT_FLOAT_EQ(card.art.height, 63);
  ASSERT_TRUE(card.label.has_value());
  EXPECT_EQ(card.label->text, "Up next in 8");
  EXPECT_EQ(card.title.text, "Chile");
  ASSERT_TRUE(card.duration.has_value());
  EXPECT_EQ(card.duration->text, "12:34");
  const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
  const ControlLayout* cancel = layout.Find(ControlId::kUpNextCancel);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(cancel, nullptr);
  EXPECT_FLOAT_EQ(play->hit.width, 136);
  EXPECT_FLOAT_EQ(cancel->hit.width, 136);
  EXPECT_FLOAT_EQ(cancel->hit.x - play->hit.Right(), 8);
  EXPECT_FLOAT_EQ(play->hit.height, 29);
  EXPECT_EQ(play->label->text, "Play now");
  EXPECT_EQ(cancel->label->text, "Cancel");
  EXPECT_NE(layout.Find(ControlId::kReplayCentre), nullptr);
}

TEST_F(UpNextTest, ATouchCardHasFullTargets) {
  Finish();
  touch_ = true;
  const Layout& layout = Compute(Size{960, 540});
  const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
  ASSERT_NE(play, nullptr);
  EXPECT_FLOAT_EQ(play->hit.height, 44);
}

TEST_F(UpNextTest, BelowTheCompactWidthTheCentreReplayGivesWay) {
  Finish();
  const Layout& layout = Compute(Size{600, 338});
  ASSERT_TRUE(layout.up_next.has_value());
  EXPECT_TRUE(layout.up_next->panel);
  EXPECT_EQ(layout.Find(ControlId::kReplayCentre), nullptr);
}

TEST_F(UpNextTest, ASmallPlayerCentresTheTextWithoutAThumbnail) {
  Finish();
  const Layout& layout = Compute(Size{400, 225});
  ASSERT_TRUE(layout.up_next.has_value());
  const UpNextLayout& card = *layout.up_next;
  EXPECT_FALSE(card.panel);
  EXPECT_TRUE(card.art.Empty());
  EXPECT_FLOAT_EQ(card.title.font_size, 17);
  EXPECT_TRUE(card.duration.has_value());
  EXPECT_NEAR(card.title.origin.x +
                  (card.title.shaped.advance * card.title.font_size / 2),
              200, 0.5);
  const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
  const ControlLayout* cancel = layout.Find(ControlId::kUpNextCancel);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(cancel, nullptr);
  EXPECT_NEAR((play->hit.x + cancel->hit.Right()) / 2, 200, 0.5);
  EXPECT_NE(layout.Find(ControlId::kSeekBar), nullptr);
}

TEST_F(UpNextTest, ANarrowPlayerDropsTheDurationAndTheSeekBar) {
  Finish();
  const Layout& layout = Compute(Size{300, 169});
  ASSERT_TRUE(layout.up_next.has_value());
  EXPECT_FALSE(layout.up_next->duration.has_value());
  EXPECT_TRUE(layout.seek_hidden);
  EXPECT_EQ(layout.Find(ControlId::kSeekBar), nullptr);
}

TEST_F(UpNextTest, AMinimalPlayerKeepsTheTitleAndPlayNow) {
  Finish();
  const Layout& layout = Compute(Size{230, 130});
  ASSERT_TRUE(layout.up_next.has_value());
  EXPECT_FALSE(layout.up_next->label.has_value());
  EXPECT_FLOAT_EQ(layout.up_next->title.font_size, 13);
  EXPECT_NE(layout.Find(ControlId::kUpNextPlay), nullptr);
  EXPECT_EQ(layout.Find(ControlId::kUpNextCancel), nullptr);
}

TEST_F(UpNextTest, APortraitPhoneStretchesTheCard) {
  umbra::ui::UiConfig config;
  config.layout = umbra::ui::Layout::kMobile;
  Start(config);
  Finish();
  const Layout& layout = Compute(Size{390, 693});
  ASSERT_TRUE(layout.up_next.has_value());
  EXPECT_FLOAT_EQ(layout.up_next->card.x, 8);
  EXPECT_FLOAT_EQ(layout.up_next->card.width, 374);
}

TEST_F(UpNextTest, RightToLeftPutsThePanelOnTheLeft) {
  umbra::ui::UiConfig config;
  config.rtl = true;
  Start(config);
  Finish();
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  EXPECT_FLOAT_EQ(layout.up_next->card.x, 16);
  EXPECT_GT(layout.up_next->art.x, layout.up_next->card.Centre().x);
  const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
  const ControlLayout* cancel = layout.Find(ControlId::kUpNextCancel);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(cancel, nullptr);
  EXPECT_GT(play->hit.x, cancel->hit.x);
}

TEST_F(UpNextTest, ThereIsNoCardWithoutANextVideoOrOverAnAd) {
  Finish(false);
  next_.reset();
  EXPECT_FALSE(Compute(Size{960, 540}).up_next.has_value());
  EXPECT_EQ(Compute(Size{960, 540}).Find(ControlId::kUpNextPlay), nullptr);
  next_ = NextVideoCard{.title = "Chile",
                        .duration_us = 0,
                        .poster = nullptr,
                        .drawer_poster = nullptr};
  Start();
  Finish();
  harness_->Send(umbra::ui::AdBreakStarted{});
  const Layout& layout = Compute(Size{960, 540});
  EXPECT_FALSE(layout.up_next.has_value());
  EXPECT_EQ(layout.Find(ControlId::kUpNextPlay), nullptr);
}

TEST_F(UpNextTest, ALongTitleIsCutToTheColumn) {
  Finish();
  next_->title = "A very long title that cannot fit beside a thumbnail at all";
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  const TextBlock& title = layout.up_next->title;
  EXPECT_LE(title.shaped.advance * title.font_size, 300 - 20 - 112 - 12);
  EXPECT_LT(title.shaped.glyphs.size(), next_->title.size());
}

TEST_F(UpNextTest, ElidingKeepsShortTextAndWholeCharacters) {
  const ShapedText whole = Shaper().Shape("Chile", TextDirection::kLeftToRight);
  EXPECT_EQ(
      ElideToWidth(Shaper(), TextDirection::kLeftToRight, "Chile", 10, 1000)
          .advance,
      whole.advance);
  const ShapedText cut = ElideToWidth(Shaper(), TextDirection::kLeftToRight,
                                      "Ñandú Ñandú Ñandú", 10, 40);
  EXPECT_LE(cut.advance * 10, 40);
  EXPECT_FALSE(cut.glyphs.empty());
}

TEST_F(UpNextTest, PlayNowAndTheThumbnailAnswerMouseAndTouch) {
  for (const SDL_MouseID device : {SDL_MouseID{1}, SDL_TOUCH_MOUSEID}) {
    for (const bool chrome_visible : {true, false}) {
      for (const bool thumbnail : {true, false}) {
        Start();
        Finish();
        const Layout& layout = Compute(Size{960, 540});
        const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
        ASSERT_NE(play, nullptr);
        ASSERT_TRUE(layout.up_next.has_value());
        Click(thumbnail ? layout.up_next->art.Centre() : play->hit.Centre(),
              chrome_visible, device);
        EXPECT_TRUE(Emitted<umbra::ui::PlayNextRequested>())
            << thumbnail << chrome_visible;
      }
    }
  }
}

TEST_F(UpNextTest, CancelStopsTheCountdownAndLeavesPlayNow) {
  Finish();
  const ControlLayout* cancel =
      Compute(Size{960, 540}).Find(ControlId::kUpNextCancel);
  ASSERT_NE(cancel, nullptr);
  Click(cancel->hit.Centre(), true);
  harness_->AdvanceMillis(10'000);
  EXPECT_FALSE(Emitted<umbra::ui::PlayNextRequested>());
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  ASSERT_TRUE(layout.up_next->label.has_value());
  EXPECT_EQ(layout.up_next->label->text, "Up next");
  EXPECT_EQ(layout.Find(ControlId::kUpNextCancel), nullptr);
  const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
  ASSERT_NE(play, nullptr);
  EXPECT_FLOAT_EQ(play->hit.width, 280);
}

TEST_F(UpNextTest, AClickOnThePanelItselfDoesNothing) {
  Finish();
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  harness_->ClearEffects();
  Click(Point{layout.up_next->card.x + 2, layout.up_next->card.y + 2}, true);
  EXPECT_TRUE(harness_->Effects().empty());
}

TEST_F(UpNextTest, AStackedCardLetsOtherControlsKeepTheirClicks) {
  Finish();
  Compute(Size{400, 225});
  ASSERT_TRUE(layout_.up_next.has_value());
  const Point empty{10, 10};
  EXPECT_TRUE(layout_.OnUpNext(empty));
  ControlLayout centre;
  centre.id = ControlId::kPlayPause;
  centre.hit = Rect{0, 0, 44, 44};
  layout_.controls.push_back(centre);
  EXPECT_FALSE(layout_.OnUpNext(empty));
  layout_.controls.pop_back();
  layout_.volume_hover = Rect{0, 0, 44, 120};
  EXPECT_FALSE(layout_.OnUpNext(empty));
  Compute(Size{960, 540});
  ASSERT_TRUE(layout_.up_next.has_value());
  layout_.volume_hover = layout_.up_next->card;
  EXPECT_TRUE(layout_.OnUpNext(layout_.up_next->card.Centre()));
}

TEST_F(UpNextTest, ASheetIsWiderAndKeepsItsBorderInside) {
  style_.settings_menu = "sheet";
  Finish();
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  const UpNextLayout& card = *layout.up_next;
  EXPECT_EQ(card.style, CardStyle::kSheet);
  EXPECT_FLOAT_EQ(card.card.width, 330);
  EXPECT_FLOAT_EQ(card.card.Right(), 940);
  EXPECT_FLOAT_EQ(card.radius, 20);
  EXPECT_FLOAT_EQ(card.art.x - card.card.x, 15);
}

TEST_F(UpNextTest, ADrawerTakesTheHeightAndNarrowsBelowTheCompactWidth) {
  style_.settings_menu = "drawer";
  Finish();
  const Layout& wide = Compute(Size{960, 540});
  ASSERT_TRUE(wide.up_next.has_value());
  EXPECT_TRUE(wide.up_next->full_height);
  EXPECT_FLOAT_EQ(wide.up_next->card.width, 304);
  EXPECT_FLOAT_EQ(wide.up_next->card.height, 540);
  EXPECT_FLOAT_EQ(wide.up_next->art.width, 260);
  EXPECT_FLOAT_EQ(wide.up_next->ring, 52);
  EXPECT_FLOAT_EQ(wide.up_next->ring_icon, 24);
  const ControlLayout* play = wide.Find(ControlId::kUpNextPlay);
  ASSERT_NE(play, nullptr);
  EXPECT_GT(play->hit.y, wide.up_next->art.Bottom());
  const Layout& compact = Compute(Size{600, 338});
  ASSERT_TRUE(compact.up_next.has_value());
  EXPECT_FLOAT_EQ(compact.up_next->card.width, 236);
}

TEST_F(UpNextTest, ADrawerTooShortForItsPictureKeepsTheTextAndButtons) {
  style_.settings_menu = "drawer";
  Finish();
  const Layout& layout = Compute(Size{700, 140});
  ASSERT_TRUE(layout.up_next.has_value());
  EXPECT_TRUE(layout.up_next->art.Empty());
  EXPECT_NE(layout.Find(ControlId::kUpNextPlay), nullptr);
}

TEST_F(UpNextTest, AListIsTextAgainstTheEndEdge) {
  style_.settings_menu = "list";
  Finish();
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  const UpNextLayout& card = *layout.up_next;
  EXPECT_TRUE(card.full_height);
  EXPECT_TRUE(card.text_buttons);
  EXPECT_TRUE(card.art.Empty());
  EXPECT_FLOAT_EQ(card.card.width, 442);
  EXPECT_FLOAT_EQ(card.title.font_size, 24);
  EXPECT_NEAR(
      card.title.origin.x + (card.title.shaped.advance * card.title.font_size),
      920, 0.5);
  const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
  const ControlLayout* cancel = layout.Find(ControlId::kUpNextCancel);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(cancel, nullptr);
  EXPECT_FLOAT_EQ(cancel->hit.Right(), 920);
  EXPECT_FLOAT_EQ(cancel->hit.x - play->hit.Right(), 20);
  EXPECT_FLOAT_EQ(play->label->font_size, 16);
}

TEST_F(UpNextTest, EndCardStyleOverridesTheSettingsMenu) {
  style_.settings_menu = "panel";
  style_.end_card_style = "list";
  Finish();
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  EXPECT_EQ(layout.up_next->style, CardStyle::kList);
  EXPECT_TRUE(layout.up_next->text_buttons);
  EXPECT_TRUE(layout.up_next->art.Empty());
}

TEST_F(UpNextTest, AFullHeightCardLeavesTheBarItsClicks) {
  for (const std::string style : {"drawer", "list"}) {
    style_.settings_menu = style;
    Start();
    Finish();
    const Layout& layout = Compute(Size{960, 540});
    ASSERT_TRUE(layout.up_next.has_value()) << style;
    const ControlLayout* fullscreen = layout.Find(ControlId::kFullscreen);
    ASSERT_NE(fullscreen, nullptr) << style;
    EXPECT_TRUE(layout.up_next->card.Contains(fullscreen->hit.Centre()));
    EXPECT_FALSE(layout.OnUpNext(fullscreen->hit.Centre())) << style;
    EXPECT_TRUE(layout.OnUpNext(Point{layout.up_next->card.Right() - 5, 5}))
        << style;
  }
}

TEST_F(UpNextTest, AnUprightThemedPlayerPutsTheCardAlongTheBottom) {
  for (const std::string style : {"panel", "sheet", "drawer", "list"}) {
    style_.settings_menu = style;
    Start();
    Finish();
    const Layout& layout = Compute(Size{600, 900});
    ASSERT_TRUE(layout.up_next.has_value()) << style;
    const UpNextLayout& card = *layout.up_next;
    EXPECT_FALSE(card.full_height) << style;
    EXPECT_FLOAT_EQ(card.card.x, 8) << style;
    EXPECT_FLOAT_EQ(card.card.width, 584) << style;
    EXPECT_FLOAT_EQ(card.card.Bottom(),
                    900 - (2 * style_.target) - style_.large - 6)
        << style;
    EXPECT_EQ(card.art.Empty(), style == "list") << style;
    const ControlLayout* replay = layout.Find(ControlId::kReplayCentre);
    if (replay != nullptr) {
      EXPECT_NEAR(replay->hit.Centre().y, 900 * 0.38F, 1) << style;
    }
  }
}

TEST_F(UpNextTest, TheCardRestsWhereCaptionsOfTheThemeDo) {
  struct Case {
    std::string style;
    Size viewport;
    std::int64_t captions_px = 0;
    bool touch = false;
    float bottom = 0;
  };
  for (const Case& item : std::vector<Case>{{.style = "panel",
                                             .viewport = {960, 540},
                                             .captions_px = 80,
                                             .bottom = 80},
                                            {.style = "sheet",
                                             .viewport = {960, 540},
                                             .captions_px = 104,
                                             .bottom = 104},
                                            {.style = "panel",
                                             .viewport = {400, 225},
                                             .captions_px = 80,
                                             .bottom = 58},
                                            {.style = "panel",
                                             .viewport = {300, 169},
                                             .captions_px = 80,
                                             .bottom = 58},
                                            {.style = "panel",
                                             .viewport = {230, 130},
                                             .captions_px = 80,
                                             .bottom = 14},
                                            {.style = "panel",
                                             .viewport = {330, 587},
                                             .captions_px = 80,
                                             .bottom = 86},
                                            {.style = "list",
                                             .viewport = {330, 587},
                                             .captions_px = 72,
                                             .touch = true,
                                             .bottom = 78}}) {
    SCOPED_TRACE(::testing::Message()
                 << item.style << " " << item.viewport.width);
    umbra::ui::UiConfig config;
    config.control_spacing =
        umbra::ui::ControlSpacing{.gap_px = 16,
                                  .button_gap_px = 20,
                                  .row_gap_px = 12,
                                  .side_px = 20,
                                  .bottom_px = 14,
                                  .captions_px = item.captions_px};
    style_.settings_menu = item.style;
    touch_ = item.touch;
    Start(config);
    Finish();
    const Layout& layout = Compute(item.viewport);
    ASSERT_TRUE(layout.up_next.has_value());
    EXPECT_FLOAT_EQ(layout.up_next->card.Bottom(),
                    item.viewport.height - item.bottom);
  }
}

TEST_F(UpNextTest, ANarrowUprightThemedPlayerKeepsThePanelAndReplay) {
  style_.settings_menu = "drawer";
  Finish();
  const Layout& layout = Compute(Size{330, 587});
  ASSERT_TRUE(layout.up_next.has_value());
  const UpNextLayout& card = *layout.up_next;
  EXPECT_TRUE(card.panel);
  EXPECT_TRUE(card.duration.has_value());
  EXPECT_FALSE(layout.seek_hidden);
  EXPECT_FLOAT_EQ(card.card.width, 314);
  EXPECT_NEAR(card.card.height, 139.9F, 0.1F);
  EXPECT_NEAR(card.title.origin.x, 150, 1);
  const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
  ASSERT_NE(play, nullptr);
  EXPECT_FLOAT_EQ(play->hit.x, 24);
  EXPECT_LT(play->hit.width, 100);
  const ControlLayout* replay = layout.Find(ControlId::kReplayCentre);
  ASSERT_NE(replay, nullptr);
  EXPECT_FLOAT_EQ(replay->hit.width, 72);
  EXPECT_NEAR(replay->hit.Centre().y, 587 * 0.38F, 1);
}

TEST_F(UpNextTest, ASmallListKeepsTextButtons) {
  style_.settings_menu = "list";
  Finish();
  const Layout& layout = Compute(Size{400, 225});
  ASSERT_TRUE(layout.up_next.has_value());
  EXPECT_FALSE(layout.up_next->panel);
  EXPECT_TRUE(layout.up_next->text_buttons);
  const ControlLayout* play = layout.Find(ControlId::kUpNextPlay);
  const ControlLayout* cancel = layout.Find(ControlId::kUpNextCancel);
  ASSERT_NE(play, nullptr);
  ASSERT_NE(cancel, nullptr);
  EXPECT_FLOAT_EQ(cancel->hit.x - play->hit.Right(), 20);
  EXPECT_NEAR((play->hit.x + cancel->hit.Right()) / 2, 200, 0.5);
}

TEST_F(UpNextTest, ATelevisionDimsPlayNowUntilItHasFocus) {
  for (const std::string style : {"panel", "list"}) {
    style_.settings_menu = style;
    umbra::ui::UiConfig config;
    config.layout = umbra::ui::Layout::kTv;
    Start(config);
    Finish();
    Compute(Size{960, 540});
    const auto fills = [this](std::optional<ControlId> focus, Rgba colour) {
      FrameInput input;
      input.view_model = snapshot_.get();
      input.layout = &layout_;
      input.style = &style_;
      input.shaper = &Shaper();
      input.catalogue = &catalogue_;
      input.viewport = layout_.viewport;
      DrawList list;
      PaintUpNextCard(list, layout_, style_,
                      UpNextPaint{.progress = 0,
                                  .counting = false,
                                  .focus = focus,
                                  .entered = 1.0F,
                                  .glass = false,
                                  .television = true});
      const ControlLayout* play = layout_.Find(ControlId::kUpNextPlay);
      return std::ranges::any_of(
          list.Commands(), [&](const DrawCommand& command) {
            const auto* fill = std::get_if<RoundedRectCommand>(&command);
            return fill != nullptr && play != nullptr &&
                   fill->rect == play->hit && fill->fill == colour;
          });
    };
    const Rgba dimmed{1, 1, 1, 0.26F};
    const Rgba white{1, 1, 1, 1};
    EXPECT_TRUE(fills(ControlId::kUpNextPlay, white)) << style;
    EXPECT_EQ(fills(ControlId::kUpNextCancel, dimmed), style == "panel")
        << style;
    EXPECT_FALSE(fills(ControlId::kUpNextCancel, white)) << style;
  }
}

TEST_F(UpNextTest, AccessibilityNamesTheCardAndItsActions) {
  Finish();
  harness_->Send(umbra::ui::Intent{umbra::ui::HideControls{}});
  const Layout& layout = Compute(Size{960, 540});
  const AccessibilityTree tree =
      BuildAccessibilityTree(AccessibilityInput{.view_model = snapshot_.get(),
                                                .layout = &layout,
                                                .catalogue = &catalogue_,
                                                .announced_through = 0});
  const AccessibleNode* card = tree.Find(kAccessibleUpNextId);
  ASSERT_NE(card, nullptr);
  EXPECT_EQ(card->name, "Up next");
  EXPECT_EQ(card->description, "Chile");
  EXPECT_EQ(card->value_text, "12:34");
  for (const std::string name : {"Play now", "Cancel"}) {
    const auto node =
        std::ranges::find(tree.nodes, name, &AccessibleNode::name);
    ASSERT_NE(node, tree.nodes.end()) << name;
    EXPECT_FALSE(node->offscreen) << name;
    EXPECT_TRUE(node->Supports(AccessibleAction::kPress)) << name;
  }
}

TEST_F(UpNextTest, AFinishedLiveStreamLeavesNoEmptyBar) {
  FinishLive();
  const Layout& layout = Compute(Size{960, 540});
  EXPECT_TRUE(layout.controls.empty());
  EXPECT_TRUE(layout.surfaces.empty());
}

TEST_F(UpNextTest, TheCardSlidesInAndTheEndedLineRises) {
  const auto moved = [](const DrawList& list) {
    for (const DrawCommand& command : list.Commands()) {
      const auto* motion = std::get_if<PushMotionCommand>(&command);
      if (motion != nullptr && motion->opacity == 0.5F) {
        return std::pair{motion->transform.e, motion->transform.f};
      }
    }
    return std::pair{0.0F, 0.0F};
  };
  Finish();
  Compute(Size{960, 540});
  EXPECT_EQ(moved(Paint(0, 0.5F)), (std::pair{13.0F, 0.0F}));
  FinishLive();
  Compute(Size{960, 540});
  EXPECT_EQ(moved(Paint(0, 0.5F)), (std::pair{0.0F, 4.0F}));
}

TEST_F(UpNextTest, ThePanelDrawsItsThumbnailAndRing) {
  Finish();
  const std::vector<std::uint8_t> pixels(std::size_t{32} * 18 * 4, 200);
  next_->poster = UpNextPoster(pixels, 32, 18);
  const Layout& layout = Compute(Size{960, 540});
  ASSERT_TRUE(layout.up_next.has_value());
  const auto images = [](const DrawList& list) {
    return std::ranges::count_if(list.Commands(), [](const DrawCommand& one) {
      return std::holds_alternative<ImageCommand>(one);
    });
  };
  const auto turned = [](const DrawList& list) {
    return std::ranges::count_if(list.Commands(), [](const DrawCommand& one) {
      const auto* motion = std::get_if<PushMotionCommand>(&one);
      return motion != nullptr && motion->transform.b != 0;
    });
  };
  const DrawList early = Paint(0.25F);
  const DrawList late = Paint(0.75F);
  EXPECT_EQ(images(early), 1);
  EXPECT_EQ(turned(early), 16);
  EXPECT_EQ(turned(late), 48);
}

TEST_F(UpNextTest, TheClockRunsSmoothlyHoldsAndRestarts) {
  UpNextClock clock;
  clock.Update(8, false, 1'000'000);
  EXPECT_FLOAT_EQ(clock.Progress(), 0);
  EXPECT_TRUE(clock.Running());
  clock.Update(8, false, 1'500'000);
  EXPECT_FLOAT_EQ(clock.Progress(), 0.5F / 8);
  clock.Update(8, true, 1'900'000);
  EXPECT_FLOAT_EQ(clock.Progress(), 0.5F / 8);
  clock.Update(5, false, 2'000'000);
  EXPECT_FLOAT_EQ(clock.Progress(), 3.0F / 8);
  clock.Update(5, false, 9'000'000);
  EXPECT_FLOAT_EQ(clock.Progress(), 4.0F / 8);
  clock.Update(0, false, 9'100'000);
  EXPECT_FALSE(clock.Running());
  clock.Update(std::nullopt, false, 9'200'000);
  clock.Update(8, false, 9'300'000);
  EXPECT_FLOAT_EQ(clock.Progress(), 0);
}

TEST_F(UpNextTest, ThePosterFillsTheThumbnailWithRoundCorners) {
  constexpr std::uint32_t kSide = 896;
  std::vector<std::uint8_t> pixels(std::size_t{kSide} * kSide * 4, 255);
  const auto poster = UpNextPoster(pixels, kSide, kSide);
  ASSERT_NE(poster, nullptr);
  EXPECT_EQ(poster->width, 448U);
  EXPECT_EQ(poster->height, 252U);
  EXPECT_EQ(poster->rgba.size(), std::size_t{448} * 252 * 4);
  EXPECT_EQ(poster->rgba[3], 0);
  EXPECT_EQ(poster->rgba[(((std::size_t{448} * 126) + 224) * 4) + 3], 255);
  EXPECT_EQ(poster->rgba[(std::size_t{224} * 4) + 3], 255);
}

TEST_F(UpNextTest, AMalformedPosterIsLeftOut) {
  const std::vector<std::uint8_t> pixels(16, 255);
  EXPECT_EQ(UpNextPoster(pixels, 4, 4), nullptr);
  EXPECT_EQ(UpNextPoster(pixels, 0, 4), nullptr);
  EXPECT_EQ(UpNextPoster({}, 100'000, 100'000), nullptr);
  EXPECT_NE(UpNextPoster(pixels, 2, 2), nullptr);
}

}
}
