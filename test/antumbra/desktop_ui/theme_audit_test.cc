#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "harness.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/menu_style.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/volume_slider.h"
#include "scenarios.h"
#include "umbra/player/text_track.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/compiled.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/embedded_themes.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/library.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/theme_files.h"
#include "umbra/ui/flat_menu.h"
#include "umbra/ui/input.h"
#include "umbra/ui/player_menu.h"
#include "umbra/ui/types.h"
#include "umbra/ui/ui_player.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::ControlView;

constexpr float kPanelRow = 29;
constexpr float kPanelHeader = 32;
constexpr std::array kWindows = {
    Size{1920, 1080}, Size{1280, 720}, Size{960, 540}, Size{640, 360},
    Size{480, 270},   Size{426, 240},  Size{320, 180}, Size{360, 640}};
constexpr std::array kLocales = {
    Locale::kEnglish, Locale::kSpanish,        Locale::kCatalan,
    Locale::kRussian, Locale::kPseudoAccented, Locale::kPseudoMirrored};
constexpr Size kRingWindow{480, 270};
constexpr double kGraphicContrast = 3.0;

struct Audited {
  std::string theme;
  std::string layout;
};

struct State {
  const char* name;
  void (*enter)(umbra::ui::Harness&);
};

umbra::ui::TrackCatalogue Tracks() {
  umbra::ui::TrackCatalogue tracks;
  tracks.audio = {
      {.id = "a-en", .label = "English", .language = "en", .selected = true},
      {.id = "a-es", .label = "", .language = "es", .selected = false}};
  tracks.quality = {
      {.id = "v0", .label = "", .height = 360, .bitrate_bps = 800'000},
      {.id = "v1", .label = "", .height = 720, .bitrate_bps = 2'500'000}};
  return tracks;
}

void WithMenu(umbra::ui::Harness& harness) {
  harness.Send(
      umbra::ui::SetMenu{.root = umbra::ui::BuildPlayerMenu(Tracks(), "")});
}

void OnDemand(umbra::ui::Harness& harness) {
  testing::Playing(harness);
  WithMenu(harness);
}

void Live(umbra::ui::Harness& harness) {
  testing::LiveBehind(harness);
  WithMenu(harness);
}

void AdBreak(umbra::ui::Harness& harness) {
  harness.Prepare(true);
  harness.Send(umbra::ui::AdBreakStarted{.owner = umbra::ui::AdInputOwner::kUi,
                                         .skippable = true,
                                         .provider_owns_skip = false,
                                         .countdown_seconds = 0,
                                         .pod_index = 1,
                                         .pod_size = 3,
                                         .click_through = true});
  harness.Send(umbra::ui::AdSkipAvailable{});
}

constexpr std::array kStates = {State{.name = "on demand", .enter = OnDemand},
                                State{.name = "live", .enter = Live},
                                State{.name = "ad break", .enter = AdBreak}};

std::vector<Audited> DesktopLayouts() {
  std::vector<Audited> audited;
  for (const umbra::theme::EmbeddedTheme& entry :
       umbra::theme::EmbeddedThemes()) {
    const std::optional<umbra::theme::CompiledTheme> theme =
        umbra::theme::ReadCompiledTheme(entry.compiled, entry.shared);
    EXPECT_TRUE(theme.has_value()) << entry.id;
    if (!theme.has_value()) {
      continue;
    }
    for (const umbra::theme::ThemeLayout& layout : theme->layouts.layouts) {
      if (layout.Serves("desktop")) {
        audited.push_back(
            Audited{.theme = std::string(theme->id), .layout = layout.name});
      }
    }
  }
  return audited;
}

struct Case {
  State state;
  Locale locale;
  Size window;
};

std::vector<Case> Cases() {
  std::vector<Case> cases;
  for (const State& state : kStates) {
    for (const Locale locale : kLocales) {
      for (const Size window : kWindows) {
        cases.push_back(
            Case{.state = state, .locale = locale, .window = window});
      }
    }
  }
  return cases;
}

class ThemeAuditTest : public ::testing::Test {
 protected:
  void SetUp() override {
    absl::StatusOr<std::unique_ptr<TextShaper>> shaper =
        TextShaper::Create(EmbeddedFontData());
    ASSERT_TRUE(shaper.ok()) << shaper.status();
    shaper_ = *std::move(shaper);
  }

  void Open(const Audited& audited) {
    absl::StatusOr<DesktopTheme> theme = OpenDesktopTheme(ThemeRequest{
        .id = audited.theme, .options = {}, .layout = audited.layout});
    ASSERT_TRUE(theme.ok()) << theme.status();
    ASSERT_EQ(theme->id, audited.theme);
    ASSERT_NE(theme->layout, nullptr);
    ASSERT_EQ(theme->layout->name, audited.layout);
    theme_ = *std::move(theme);
    Select(umbra::theme::Contexts{});
  }

  void Select(const umbra::theme::Contexts& contexts) {
    std::vector<umbra::theme::Diagnostic> diagnostics;
    ASSERT_TRUE(theme_.feed->Select(umbra::theme::Palette::kSrgb, contexts,
                                    diagnostics));
    const absl::StatusOr<Style> style = StyleOf(*theme_.feed);
    ASSERT_TRUE(style.ok()) << style.status();
    style_ = *style;
  }

  void Enter(const State& state, Locale locale, float width = 640,
             umbra::ui::Layout mode = umbra::ui::Layout::kDesktop) {
    umbra::ui::UiConfig config;
    config.layout = mode;
    config.rtl = locale == Locale::kPseudoMirrored;
    config.theme_layout = theme_.layout;
    config.viewport_controls = ViewportControlsFor(Size{width, 0}, false);
    if (style_.settings_menu == "sheet" || style_.settings_menu == "drawer") {
      config.themed_menu = true;
      config.flat_menu = style_.settings_menu == "sheet"
                             ? umbra::ui::FlatMenu::kSheet
                             : umbra::ui::FlatMenu::kDrawer;
    }
    harness_ = std::make_unique<umbra::ui::Harness>(config);
    state.enter(*harness_);
    catalogue_ = StringCatalogue(locale);
    snapshot_ = harness_->Snapshot();
  }

  Layout Place(Size window, bool follow_focus = true, bool touch = false) {
    snapshot_ = harness_->Snapshot();
    const bool reveal_volume = follow_focus &&
                               snapshot_->modes.chrome_visible &&
                               (snapshot_->focus.target == ControlId::kMute ||
                                snapshot_->focus.target == ControlId::kVolume);
    return ComputeLayout(LayoutInput{.viewport = window,
                                     .view_model = snapshot_.get(),
                                     .style = &style_,
                                     .shaper = shaper_.get(),
                                     .catalogue = &catalogue_,
                                     .volume_open = reveal_volume,
                                     .volume_touch = touch});
  }

  std::vector<ControlId> Focusable() {
    std::vector<ControlId> ids;
    for (const ControlView& control : harness_->Snapshot()->controls.controls) {
      if (control.focusable) {
        ids.push_back(control.id);
      }
    }
    return ids;
  }

  std::vector<ControlId> Traverse(bool backward) {
    std::vector<ControlId> visited;
    for (std::size_t step = 0; step <= Focusable().size(); ++step) {
      harness_->Send(umbra::ui::FocusTraverse{.backward = backward});
      const auto target = harness_->Snapshot()->focus.target;
      if (!target || std::ranges::find(visited, *target) != visited.end()) {
        break;
      }
      visited.push_back(*target);
    }
    return visited;
  }

  DrawList Paint(const Layout& layout) {
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout;
    input.style = &style_;
    input.shaper = shaper_.get();
    input.catalogue = &catalogue_;
    input.chrome_alpha = 1.0F;
    input.viewport = layout.viewport;
    return Compose(input);
  }

  AccessibilityTree Tree(const Layout& layout) {
    return BuildAccessibilityTree(
        AccessibilityInput{.view_model = snapshot_.get(),
                           .layout = &layout,
                           .catalogue = &catalogue_,
                           .announced_through = 0});
  }

  void ExpectTraversalReachesEveryControl() {
    const std::vector<ControlId> expected = Focusable();
    ASSERT_FALSE(expected.empty());
    EXPECT_TRUE(std::ranges::is_permutation(Traverse(false), expected));
    EXPECT_TRUE(std::ranges::is_permutation(Traverse(true), expected));
  }

  void ExpectFullSizeTargets(Size window) {
    const Layout layout = Place(window, false);
    ExpectNoOverlap(layout);
    const std::vector<ControlId> focusable = Focusable();
    std::optional<Layout> volume_open;
    if (layout.volume_available) {
      EXPECT_EQ(layout.Find(ControlId::kVolume), nullptr);
      harness_->Send(umbra::ui::FocusControl{.id = ControlId::kVolume});
      volume_open = Place(window);
      EXPECT_TRUE(volume_open->volume_hover.has_value());
      ExpectOnlyMakesRoom(layout, *volume_open);
    } else if (std::ranges::find(focusable, ControlId::kVolume) !=
               focusable.end()) {
      EXPECT_LE(window.width, kSmallPlayerWidth);
    }
    const Rect screen{0, 0, window.width, window.height};
    for (const ControlId id : focusable) {
      SCOPED_TRACE(static_cast<int>(id));
      const bool volume = id == ControlId::kVolume;
      if (volume && !volume_open) {
        continue;
      }
      const Layout& active = volume ? *volume_open : layout;
      const ControlLayout* control = active.Find(id);
      ASSERT_NE(control, nullptr);
      if (volume) {
        EXPECT_EQ(std::min(control->hit.width, control->hit.height),
                  kVolumeGrab);
        EXPECT_GE(std::max(control->hit.width, control->hit.height),
                  style_.target);
      } else {
        EXPECT_GE(control->hit.width, style_.target);
        EXPECT_GE(control->hit.height, style_.target);
      }
      EXPECT_GE(control->hit.x, screen.x);
      EXPECT_GE(control->hit.y, screen.y);
      EXPECT_LE(control->hit.Right(), screen.Right());
      EXPECT_LE(control->hit.Bottom(), screen.Bottom());
      EXPECT_EQ(active.HitTest(control->hit.Centre()), id);
      EXPECT_FALSE(active.IntersectsProviderReserved(control->hit));
    }
  }

  [[nodiscard]] float Leading(const Rect& rect) const {
    return snapshot_->modes.rtl ? -rect.Right() : rect.x;
  }

  [[nodiscard]] float Trailing(const Rect& rect) const {
    return snapshot_->modes.rtl ? -rect.x : rect.Right();
  }

  void ExpectOnlyMakesRoom(const Layout& closed, const Layout& open) {
    const ControlLayout* mute = closed.Find(ControlId::kMute);
    const ControlLayout* volume = open.Find(ControlId::kVolume);
    ASSERT_NE(mute, nullptr);
    ASSERT_NE(volume, nullptr);
    const std::vector<ControlId> focusable = Focusable();
    const bool upward = volume->hit.height > volume->hit.width;
    for (const ControlLayout& before : closed.controls) {
      SCOPED_TRACE(static_cast<int>(before.id));
      const ControlLayout* after = open.Find(before.id);
      ASSERT_NE(after, nullptr);
      EXPECT_EQ(after->hit.y, before.hit.y);
      EXPECT_EQ(after->hit.height, before.hit.height);
      const bool kept = open.volume_right_group
                            ? Leading(before.hit) >= Trailing(mute->hit)
                            : Leading(before.hit) <= Leading(mute->hit);
      if (upward || kept) {
        EXPECT_EQ(after->hit, before.hit);
      } else if (before.id != ControlId::kSeekBar) {
        EXPECT_EQ(after->hit.width, before.hit.width);
      }
      if (std::ranges::find(focusable, before.id) != focusable.end()) {
        EXPECT_EQ(open.HitTest(after->hit.Centre()), before.id);
      }
    }
  }

  static void ExpectNoOverlap(const Layout& layout) {
    for (auto first = layout.controls.begin(); first != layout.controls.end();
         ++first) {
      for (auto second = std::next(first); second != layout.controls.end();
           ++second) {
        EXPECT_TRUE(first->hit.Intersected(second->hit).Empty());
      }
    }
  }

  std::vector<Rect> Boxes(const Layout& layout,
                          const std::vector<umbra::player::TextCue>& cues) {
    FrameInput input;
    input.view_model = snapshot_.get();
    input.layout = &layout;
    input.style = &style_;
    input.shaper = shaper_.get();
    input.catalogue = &catalogue_;
    input.chrome_alpha = 1.0F;
    input.viewport = layout.viewport;
    input.captions = &cues;
    input.media_time_us = 500000;
    std::vector<Rect> boxes;
    const DrawList painted = Compose(input);
    for (const DrawCommand& command : painted.Commands()) {
      if (const auto* box = std::get_if<RoundedRectCommand>(&command)) {
        boxes.push_back(box->rect);
      }
    }
    return boxes;
  }

  void ExpectCaptionClearOfControls(Size window, const std::string& text) {
    const Layout layout = Place(window);
    umbra::player::TextCue cue;
    cue.start_time = 0;
    cue.end_time = 1;
    umbra::player::StyledTextRun run;
    run.text = text;
    cue.runs.push_back(std::move(run));
    std::vector<Rect> added = Boxes(layout, {cue});
    for (const Rect& box : Boxes(layout, {})) {
      const auto match = std::ranges::find(added, box);
      if (match != added.end()) {
        added.erase(match);
      }
    }
    ASSERT_EQ(added.size(), 1U);
    for (const ControlLayout& control : layout.controls) {
      SCOPED_TRACE(static_cast<int>(control.id));
      EXPECT_TRUE(added.front().Intersected(control.hit).Empty());
    }
  }

  void ExpectNames(Size window) {
    const Layout closed = Place(window, false);
    if (closed.volume_available) {
      const AccessibilityTree tree = Tree(closed);
      const AccessibleNode* volume =
          tree.Find(kAccessibleControlBase +
                    static_cast<std::uint32_t>(ControlId::kVolume));
      ASSERT_NE(volume, nullptr);
      EXPECT_TRUE(volume->offscreen);
      harness_->Send(umbra::ui::FocusControl{.id = ControlId::kVolume});
    }
    const Layout layout = Place(window);
    const AccessibilityTree tree = Tree(layout);
    for (const ControlView& control : snapshot_->controls.controls) {
      if (!control.visible) {
        continue;
      }
      SCOPED_TRACE(control.name);
      const AccessibleNode* node = tree.Find(
          kAccessibleControlBase + static_cast<std::uint32_t>(control.id));
      if (!umbra::ui::AllowsViewportControl(layout.viewport_controls,
                                            control.id)) {
        EXPECT_EQ(node, nullptr);
        EXPECT_FALSE(control.focusable);
        continue;
      }
      if (control.id == ControlId::kVolume && !layout.volume_available) {
        EXPECT_EQ(node, nullptr);
        EXPECT_LE(window.width, kSmallPlayerWidth);
        continue;
      }
      ASSERT_NE(node, nullptr);
      ASSERT_FALSE(control.label_key.empty());
      EXPECT_EQ(node->name, catalogue_.Resolve(control.label_key, {}));
      EXPECT_FALSE(node->name.empty());
      EXPECT_NE(node->name, control.label_key);
      EXPECT_FALSE(node->offscreen);
    }
  }

  [[nodiscard]] float ListRow(Size window) const {
    const umbra::ui::Layout mode = snapshot_->modes.layout;
    if (mode == umbra::ui::Layout::kTv) {
      return 47.4F;
    }
    const bool small = window.height <= window.width && window.width < 480;
    const bool touch = mode == umbra::ui::Layout::kMobile;
    if (small) {
      return touch ? 34.9F : 24.9F;
    }
    return touch ? 39.6F : 29.6F;
  }

  [[nodiscard]] float SheetRow(const MenuRowLayout& row, MenuLookKind kind,
                               Size window) const {
    const umbra::ui::Layout mode = snapshot_->modes.layout;
    const bool touch = mode == umbra::ui::Layout::kMobile;
    const bool drawer = kind == MenuLookKind::kDrawer;
    const bool upright = window.height > window.width;
    if (row.header) {
      return touch ? 42.0F : 32.0F;
    }
    switch (row.shape) {
      case MenuRowShape::kRow:
        if (touch) {
          return 42.0F;
        }
        return drawer ? 26.0F : kPanelRow;
      case MenuRowShape::kPill:
        return touch ? 44.0F : 26.875F;
      case MenuRowShape::kChip:
        if (touch) {
          return 42.875F;
        }
        return upright && row.label.font_size < 12.5F ? 23.525F : 24.875F;
      case MenuRowShape::kBar:
        return touch ? kGroupTouchBarsHeight : kGroupBarsHeight;
      case MenuRowShape::kSegment:
      case MenuRowShape::kOpener:
        break;
    }
    if (touch) {
      return 42.875F;
    }
    return drawer ? 22.875F : 24.875F;
  }

  void ExpectSheetRow(const MenuRowLayout& row, const MenuLayout& menu,
                      Size window) const {
    const float height = SheetRow(row, menu.look->kind, window);
    if (row.hit.height > 0 && row.hit.Bottom() < menu.panel.Bottom() &&
        row.hit.y > menu.panel.y) {
      EXPECT_NEAR(row.hit.height, height, 1.0F / 32);
    }
    if (row.highlighted) {
      EXPECT_NEAR(row.hit.height, height, 1.0F / 32);
    }
  }

  void ExpectMenuRows(Size window, std::set<std::int32_t>& reached,
                      std::int32_t section = -1) {
    const Layout layout = Place(window);
    ASSERT_TRUE(layout.menu.has_value());
    const Rect screen{0, 0, window.width, window.height};
    for (const MenuRowLayout& row : layout.menu->rows) {
      const bool sheet = layout.menu->look.has_value() &&
                         (layout.menu->look->kind == MenuLookKind::kSheet ||
                          layout.menu->look->kind == MenuLookKind::kDrawer);
      if (!sheet) {
        EXPECT_GE(row.hit.width, style_.target);
      }
      if (sheet) {
        ExpectSheetRow(row, *layout.menu, window);
      } else if (!layout.menu->look.has_value()) {
        EXPECT_GE(row.hit.height, style_.target);
      } else if (layout.menu->look->kind == MenuLookKind::kList) {
        EXPECT_NEAR(row.hit.height, ListRow(window), 1.0F / 64);
      } else if (!row.header && !layout.menu->more_below &&
                 row.hit.y == layout.menu->look->list_top &&
                 row.hit.height < kPanelRow) {
        EXPECT_FALSE(row.highlighted);
      } else if (row.hit.Bottom() < layout.menu->panel.Bottom()) {
        EXPECT_FLOAT_EQ(row.hit.height, row.header ? kPanelHeader : kPanelRow);
      } else {
        EXPECT_TRUE(layout.menu->more_below);
        EXPECT_FALSE(row.highlighted);
      }
      EXPECT_EQ(row.hit.Intersected(screen), row.hit);
      EXPECT_FALSE(row.label.text.empty());
      if (row.highlighted && (!sheet || row.section == section)) {
        reached.insert(row.item);
      }
    }
    for (const AccessibleNode& node : Tree(layout).nodes) {
      if (node.id >= kAccessibleMenuItemBase) {
        EXPECT_FALSE(node.name.empty());
      }
    }
  }

  void ExpectEverySubmenuEntry(Size window) {
    harness_->Send(umbra::ui::Activate{.id = ControlId::kSettings});
    const auto root = harness_->Snapshot()->menu.root;
    ASSERT_NE(root, nullptr);
    const bool sheet =
        style_.settings_menu == "sheet" || style_.settings_menu == "drawer";
    std::uint32_t section = 0;
    for (const umbra::ui::MenuNode& submenu : root->children) {
      const std::uint32_t at = section++;
      harness_->Send(umbra::ui::MenuPick{.index = at});
      const bool shown = sheet && umbra::ui::ShownInline(submenu);
      const bool across = shown && !(style_.settings_menu == "drawer" &&
                                     submenu.id == "quality");
      const bool rtl = snapshot_->modes.rtl;
      const umbra::ui::Direction onward =
          rtl ? umbra::ui::Direction::kLeft : umbra::ui::Direction::kRight;
      if (across) {
        const std::uint32_t start = harness_->Snapshot()->menu.highlighted;
        for (std::uint32_t step = 0; step < start; ++step) {
          harness_->Send(umbra::ui::MenuNavigate{
              .direction = rtl ? umbra::ui::Direction::kRight
                               : umbra::ui::Direction::kLeft});
        }
      }
      std::set<std::int32_t> reached;
      for (std::size_t step = 0; step < submenu.children.size(); ++step) {
        ExpectMenuRows(window, reached,
                       shown ? static_cast<std::int32_t>(at) : -1);
        harness_->Send(umbra::ui::MenuNavigate{
            .direction = across ? onward : umbra::ui::Direction::kDown});
      }
      EXPECT_EQ(reached.size(), submenu.children.size()) << submenu.id;
      if (!shown) {
        harness_->Send(umbra::ui::MenuBack{});
      }
    }
  }

  void ExpectRing(ControlId id) {
    harness_->Send(umbra::ui::FocusControl{.id = id});
    const Layout layout = Place(kRingWindow);
    const ControlLayout* control = layout.Find(id);
    ASSERT_NE(control, nullptr);
    const Rect screen{0, 0, kRingWindow.width, kRingWindow.height};
    int rings = 0;
    const DrawList painted = Paint(layout);
    for (const DrawCommand& command : painted.Commands()) {
      const auto* box = std::get_if<RoundedRectCommand>(&command);
      if (box == nullptr || box->border_width <= 0 || box->fill.alpha != 0 ||
          box->border != style_.focus_ring) {
        continue;
      }
      ++rings;
      EXPECT_FALSE(box->rect.Intersected(screen).Empty());
      EXPECT_FALSE(box->rect.Intersected(control->hit).Empty());
    }
    EXPECT_EQ(rings, 1);
  }

  void ExpectRingContrast() const {
    const Rgba ring = style_.focus_ring;
    const Rgba scrim = style_.scrim;
    const double ring_luminance = umbra::theme::RelativeLuminance(
        {.red = ring.red, .green = ring.green, .blue = ring.blue, .alpha = 1});
    const double bar_luminance = umbra::theme::RelativeLuminance(
        {.red = static_cast<double>(scrim.red) * scrim.alpha,
         .green = static_cast<double>(scrim.green) * scrim.alpha,
         .blue = static_cast<double>(scrim.blue) * scrim.alpha,
         .alpha = 1});
    EXPECT_GE(umbra::theme::ContrastRatio(ring_luminance, bar_luminance),
              kGraphicContrast);
  }

  std::unique_ptr<TextShaper> shaper_;
  DesktopTheme theme_;
  Style style_;
  StringCatalogue catalogue_;
  std::unique_ptr<umbra::ui::Harness> harness_;
  std::shared_ptr<const umbra::ui::ViewModel> snapshot_;
};

std::string Where(const Audited& audited, const State& state, Size window,
                  Locale locale) {
  return absl::StrCat(audited.theme, " ", audited.layout, ", ", state.name,
                      ", ", window.width, "x", window.height, ", locale ",
                      static_cast<int>(locale));
}

TEST_F(ThemeAuditTest, EveryEmbeddedThemeHasADesktopLayoutToAudit) {
  umbra::theme::ThemeLibrary library;
  std::vector<umbra::theme::Diagnostic> diagnostics;
  ASSERT_TRUE(library.AddEmbedded(umbra::theme::EmbeddedThemes(), diagnostics));
  std::set<std::string> embedded;
  for (const umbra::theme::ThemeInfo& theme : library.Themes()) {
    embedded.insert(theme.id);
  }
  std::set<std::string> audited;
  for (const Audited& entry : DesktopLayouts()) {
    audited.insert(entry.theme);
  }
  EXPECT_FALSE(embedded.empty());
  EXPECT_EQ(embedded, audited);
}

TEST_F(ThemeAuditTest, TabReachesEveryControlAndEachOneIsAFullSizeTarget) {
  for (const Audited& audited : DesktopLayouts()) {
    Open(audited);
    ASSERT_GT(style_.target, 0.0F);
    for (const auto& [state, locale, window] : Cases()) {
      SCOPED_TRACE(Where(audited, state, window, locale));
      Enter(state, locale, window.width);
      ExpectTraversalReachesEveryControl();
      ExpectFullSizeTargets(window);
    }
  }
}

TEST_F(ThemeAuditTest, ACaptionNeverCoversAControlWhileTheControlsShow) {
  for (const Audited& audited : DesktopLayouts()) {
    Open(audited);
    for (const State& state : kStates) {
      for (const Size window : kWindows) {
        SCOPED_TRACE(Where(audited, state, window, Locale::kEnglish));
        Enter(state, Locale::kEnglish, window.width);
        ExpectCaptionClearOfControls(window,
                                     "Captions stay on over the picture");
      }
    }
  }
}

TEST_F(ThemeAuditTest, EveryControlIsNamedForAssistiveTechnology) {
  for (const Audited& audited : DesktopLayouts()) {
    Open(audited);
    for (const auto& [state, locale, window] : Cases()) {
      SCOPED_TRACE(Where(audited, state, window, locale));
      Enter(state, locale, window.width);
      ExpectNames(window);
    }
  }
}

TEST_F(ThemeAuditTest, EveryMenuEntryCanBeReachedAndIsAFullSizeNamedTarget) {
  for (const Audited& audited : DesktopLayouts()) {
    Open(audited);
    for (const Locale locale : kLocales) {
      for (const Size window : kWindows) {
        SCOPED_TRACE(Where(audited, kStates.front(), window, locale));
        Enter(kStates.front(), locale, window.width);
        ExpectEverySubmenuEntry(window);
      }
    }
  }
}

TEST_F(ThemeAuditTest, ASheetNamesEveryChoiceByItsSectionAndTakesAPressThere) {
  Open({.theme = "cat.lux.theme.lantern", .layout = "inline"});
  Enter(kStates.front(), Locale::kEnglish);
  harness_->Send(umbra::ui::Activate{.id = ControlId::kSettings});
  const Layout layout = Place({960, 540});
  ASSERT_TRUE(layout.menu.has_value());
  EXPECT_EQ(layout.menu->panel.width, 424);
  EXPECT_EQ(layout.menu->panel.Right(), 940);
  EXPECT_EQ(layout.menu->panel.Bottom(), 456);
  EXPECT_FALSE(layout.menu->close.has_value());
  std::set<std::uint32_t> ids;
  std::optional<std::uint32_t> second_language;
  for (const AccessibleNode& node : Tree(layout).nodes) {
    if (node.id < kAccessibleMenuItemBase) {
      continue;
    }
    EXPECT_TRUE(ids.insert(node.id).second) << node.name;
    EXPECT_FALSE(node.description.empty()) << node.name;
    if (node.menu_target->id == "audio:a-es") {
      second_language = node.id;
    }
  }
  ASSERT_TRUE(second_language.has_value());
  const std::optional<umbra::ui::Intent> press =
      IntentForAction(Tree(layout), *second_language, AccessibleAction::kPress);
  ASSERT_TRUE(press.has_value());
  harness_->Send(*press);
  const auto chosen = harness_->Snapshot();
  EXPECT_TRUE(chosen->menu.open);
  ASSERT_EQ(chosen->menu.path.size(), 1U);
  EXPECT_EQ(chosen->menu.root->children[chosen->menu.path.front()].id, "audio");
  EXPECT_EQ(chosen->menu.highlighted, 1U);
}

TEST_F(ThemeAuditTest, SheetsAndDrawersMatchCompactSettingsGeometry) {
  for (const Audited& audited :
       {Audited{.theme = "cat.lux.theme.lantern", .layout = "inline"},
        Audited{.theme = "cat.lux.theme.beam", .layout = "edge"}}) {
    SCOPED_TRACE(audited.theme);
    Open(audited);
    Enter(kStates.front(), Locale::kEnglish);
    harness_->Send(umbra::ui::Activate{.id = ControlId::kSettings});
    const Layout small = Place({400, 225});
    ASSERT_TRUE(small.menu && small.menu->close && small.menu->close->icon);
    const Rect icon = *small.menu->close->icon;
    EXPECT_EQ(icon.x, 366);
    EXPECT_EQ(icon.y, 10);
    EXPECT_EQ(icon.width, 22);
    EXPECT_EQ(icon.height, 22);
    const Layout compact = Place({600, 338});
    ASSERT_TRUE(compact.menu && compact.menu->close &&
                compact.menu->close->icon);
    const bool drawer = audited.layout == "edge";
    const Layout small_touch = Place({400, 225}, true, true);
    ASSERT_TRUE(small_touch.menu);
    EXPECT_EQ(small_touch.menu->panel.y, 0);
    EXPECT_EQ(small_touch.menu->panel.height, drawer ? 225 : 205);
    const float icon_inset = drawer ? 16 : 17;
    EXPECT_EQ(compact.menu->panel.Right() - compact.menu->close->icon->Right(),
              icon_inset);
    EXPECT_EQ(compact.menu->close->icon->y - compact.menu->panel.y, icon_inset);
    for (const float width : {620.0F, 799.0F, 800.0F}) {
      const Layout touch = Place({width, 394}, true, true);
      ASSERT_TRUE(touch.menu);
      const bool lowered = !drawer && width < 800;
      EXPECT_EQ(touch.menu->panel.width, drawer ? 304 : 470);
      const float sheet_bottom = lowered ? 384 : 310;
      EXPECT_EQ(touch.menu->panel.Bottom(), drawer ? 394 : sheet_bottom);
      EXPECT_EQ(touch.MenuCoversChrome(), lowered);
      if (lowered) {
        EXPECT_GE(touch.menu->panel.y, 10);
      }
    }
  }
}

TEST_F(ThemeAuditTest, TelevisionSheetUsesTheDesignedInsets) {
  constexpr Size viewport{1920, 1080};
  for (const auto& [audited, bottom] :
       {std::pair{Audited{.theme = "cat.lux.theme.lantern", .layout = "inline"},
                  84.0F},
        std::pair{Audited{.theme = "cat.lux.theme.opal", .layout = "two_rows"},
                  98.0F}}) {
    SCOPED_TRACE(audited.theme);
    Open(audited);
    for (const Locale locale : {Locale::kEnglish, Locale::kPseudoMirrored}) {
      Enter(kStates.front(), locale, viewport.width, umbra::ui::Layout::kTv);
      harness_->Send(umbra::ui::Activate{.id = ControlId::kSettings});
      const Layout layout = Place(viewport);
      ASSERT_TRUE(layout.menu);
      const Rect panel = layout.menu->panel;
      EXPECT_EQ(panel.width, 424);
      EXPECT_EQ(viewport.height - panel.Bottom(), bottom);
      EXPECT_EQ(locale == Locale::kPseudoMirrored
                    ? panel.x
                    : viewport.width - panel.Right(),
                20);
    }
  }
}

TEST_F(ThemeAuditTest, ASheetRisesAndADrawerComesFromTheEdge) {
  for (const Audited& audited :
       {Audited{.theme = "cat.lux.theme.lantern", .layout = "inline"},
        Audited{.theme = "cat.lux.theme.beam", .layout = "edge"}}) {
    SCOPED_TRACE(audited.theme);
    const bool drawer = audited.layout == "edge";
    Open(audited);
    Enter(kStates.front(), Locale::kEnglish);
    const auto animations =
        umbra::theme::DecodeAnimationsSection(theme_.feed->Bodies().at(
            static_cast<std::size_t>(umbra::theme::ThemeSection::kAnimations)));
    ASSERT_TRUE(animations.ok()) << animations.status();
    MenuMotion motion;
    motion.SetTracks({.open = animations->contains("menu.open"),
                      .close = animations->contains("menu.close")});
    motion.Follow(*harness_->Snapshot(), Place({960, 540}), 0, false);
    harness_->Send(umbra::ui::Activate{.id = ControlId::kSettings});
    const Layout open = Place({960, 540});
    motion.Follow(*snapshot_, open, 1'000, false);
    const MenuPose first = motion.PoseAt(1'000);
    EXPECT_NEAR(first.shift_y, drawer ? 0.0F : 14.0F, 0.05F);
    EXPECT_NEAR(first.shift_x, drawer ? 304.0F : 0.0F, 0.05F);
    EXPECT_NEAR(first.scale, drawer ? 1.0F : 0.96F, 0.001F);
    EXPECT_NEAR(first.opacity, drawer ? 1.0F : 0.0F, 0.001F);
    const MenuPose settled = motion.PoseAt(1'000'000);
    EXPECT_FLOAT_EQ(settled.shift_x, 0.0F);
    EXPECT_FLOAT_EQ(settled.shift_y, 0.0F);
    harness_->Send(umbra::ui::MenuBack{});
    motion.Follow(*harness_->Snapshot(), Place({960, 540}), 2'000'000, false);
    const MenuPose leaving = motion.PoseAt(2'109'000);
    ASSERT_NE(leaving.leaving, nullptr);
    if (drawer) {
      EXPECT_GT(leaving.shift_x, 280.0F);
    } else {
      EXPECT_LT(leaving.opacity, 0.1F);
      EXPECT_GT(leaving.shift_y, 7.0F);
    }
    EXPECT_EQ(motion.PoseAt(2'300'000).leaving, nullptr);
  }
}

TEST_F(ThemeAuditTest, TheFocusedControlShowsARingThatStandsOutFromTheBar) {
  for (const Audited& audited : DesktopLayouts()) {
    Open(audited);
    for (const bool high_contrast : {false, true}) {
      umbra::theme::Contexts contexts;
      contexts.high_contrast = high_contrast;
      Select(contexts);
      SCOPED_TRACE(
          absl::StrCat(audited.theme, high_contrast ? " high contrast" : ""));
      ExpectRingContrast();
      for (const State& state : kStates) {
        SCOPED_TRACE(state.name);
        Enter(state, Locale::kEnglish);
        for (const ControlId id : Focusable()) {
          SCOPED_TRACE(static_cast<int>(id));
          ExpectRing(id);
        }
      }
    }
  }
}

}
}
