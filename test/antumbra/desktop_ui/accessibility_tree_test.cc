#include "lux/desktop_ui/accessibility_tree.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/strings.h"
#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::ControlKind;
using umbra::ui::ControlView;
using umbra::ui::MenuItemKind;
using umbra::ui::MenuNode;
using umbra::ui::Politeness;

ControlView Button(ControlId id, std::string label_key) {
  ControlView control;
  control.id = id;
  control.kind = ControlKind::kButton;
  control.visible = true;
  control.enabled = true;
  control.focusable = true;
  control.label_key = std::move(label_key);
  return control;
}

ControlView Slider(ControlId id, std::string label_key, double now) {
  ControlView control = Button(id, std::move(label_key));
  control.kind = ControlKind::kSlider;
  control.role = umbra::ui::Role::kSlider;
  control.value_min = 0;
  control.value_max = 1;
  control.value_now = now;
  return control;
}

struct Fixture {
  umbra::ui::ViewModel view_model;
  Layout layout;
  StringCatalogue catalogue;

  Fixture() {
    view_model.modes.chrome_visible = true;
    layout.viewport = Size{480, 300};
    layout.volume_available = true;
    const ControlView play = Button(ControlId::kPlayPause, "control.play");
    ControlView mute = Button(ControlId::kMute, "control.mute");
    mute.kind = ControlKind::kToggleButton;
    mute.pressed = false;
    ControlView seek = Slider(ControlId::kSeekBar, "control.seek", 0.25);
    seek.value_text = umbra::ui::ValueText{
        .key = "value.time_of_total",
        .args = {{.name = "elapsed_s", .value = std::int64_t{15}},
                 {.name = "total_s", .value = std::int64_t{60}}}};
    ControlView volume = Slider(ControlId::kVolume, "control.volume", 0.5);
    volume.value_text = umbra::ui::ValueText{
        .key = "value.percent",
        .args = {{.name = "percent", .value = std::int64_t{50}}}};
    ControlView settings = Button(ControlId::kSettings, "control.settings");
    settings.kind = ControlKind::kMenuButton;
    settings.expanded = false;
    view_model.controls.controls = {play, mute, seek, volume, settings};
    float x = 0;
    for (const ControlView& control : view_model.controls.controls) {
      ControlLayout placed;
      placed.id = control.id;
      placed.kind = control.kind;
      placed.hit = Rect{x, 260, 40, 40};
      x += 40;
      layout.controls.push_back(placed);
    }
    view_model.focus.target = ControlId::kPlayPause;
  }

  [[nodiscard]] AccessibilityTree Build(std::uint64_t announced = 0) const {
    return BuildAccessibilityTree(
        AccessibilityInput{.view_model = &view_model,
                           .layout = &layout,
                           .catalogue = &catalogue,
                           .announced_through = announced});
  }
};

TextBlock Text(std::string text) {
  TextBlock block;
  block.text = std::move(text);
  return block;
}

umbra::ui::Announcement Spoken(std::uint64_t sequence, std::string key,
                               Politeness politeness) {
  umbra::ui::Announcement announcement;
  announcement.sequence = sequence;
  announcement.key = std::move(key);
  announcement.politeness = politeness;
  return announcement;
}

std::uint32_t IdOf(ControlId id) {
  return kAccessibleControlBase + static_cast<std::uint32_t>(id);
}

TEST(AccessibilityTreeTest, AVolumeSliderThatCannotOpenIsLeftOut) {
  Fixture fixture;
  fixture.layout.volume_available = false;
  const AccessibilityTree tree = fixture.Build();

  EXPECT_EQ(tree.Find(IdOf(ControlId::kVolume)), nullptr);
  EXPECT_NE(tree.Find(IdOf(ControlId::kMute)), nullptr);
}

TEST(AccessibilityTreeTest, ControlsCarryRolesNamesValuesAndBounds) {
  const Fixture fixture;
  const AccessibilityTree tree = fixture.Build();

  ASSERT_FALSE(tree.nodes.empty());
  const AccessibleNode& root = tree.nodes.front();
  EXPECT_EQ(root.id, kAccessibleRootId);
  EXPECT_EQ(root.role, AccessibleRole::kGroup);
  EXPECT_EQ(root.children.size(), 5U);

  const AccessibleNode* play = tree.Find(IdOf(ControlId::kPlayPause));
  ASSERT_NE(play, nullptr);
  EXPECT_EQ(play->role, AccessibleRole::kButton);
  EXPECT_EQ(play->name, "Play");
  EXPECT_TRUE(play->focused);
  EXPECT_TRUE(play->Supports(AccessibleAction::kPress));
  EXPECT_EQ(play->bounds.x, 0);
  EXPECT_EQ(play->bounds.width, 40);
  EXPECT_FALSE(play->offscreen);

  const AccessibleNode* mute = tree.Find(IdOf(ControlId::kMute));
  ASSERT_NE(mute, nullptr);
  EXPECT_EQ(mute->role, AccessibleRole::kToggleButton);
  EXPECT_EQ(mute->pressed, std::optional<bool>(false));

  const AccessibleNode* seek = tree.Find(IdOf(ControlId::kSeekBar));
  ASSERT_NE(seek, nullptr);
  EXPECT_EQ(seek->role, AccessibleRole::kSlider);
  EXPECT_EQ(seek->name, "Seek");
  EXPECT_FALSE(seek->value_text.empty());
  EXPECT_EQ(seek->value_now, std::optional<double>(0.25));
  EXPECT_TRUE(seek->Supports(AccessibleAction::kIncrement));
  EXPECT_FALSE(seek->Supports(AccessibleAction::kPress));

  const AccessibleNode* volume = tree.Find(IdOf(ControlId::kVolume));
  ASSERT_NE(volume, nullptr);
  EXPECT_EQ(volume->role, AccessibleRole::kSlider);
  EXPECT_EQ(volume->name, "Volume");
  EXPECT_EQ(volume->value_now, std::optional<double>(0.5));
  EXPECT_EQ(volume->value_text, "50%");

  const AccessibleNode* settings = tree.Find(IdOf(ControlId::kSettings));
  ASSERT_NE(settings, nullptr);
  EXPECT_EQ(settings->role, AccessibleRole::kMenuButton);
  EXPECT_EQ(settings->expanded, std::optional<bool>(false));
  EXPECT_EQ(tree.focus, std::optional<std::uint32_t>(play->id));
}

TEST(AccessibilityTreeTest, TvChromeOmitsTheVolumeSlider) {
  Fixture fixture;
  fixture.view_model.modes.layout = umbra::ui::Layout::kTv;
  const AccessibilityTree tree = fixture.Build();
  EXPECT_EQ(tree.Find(IdOf(ControlId::kVolume)), nullptr);
  EXPECT_NE(tree.Find(IdOf(ControlId::kMute)), nullptr);
}

TEST(AccessibilityTreeTest, IdsStayStableAcrossBuilds) {
  Fixture fixture;
  const AccessibilityTree first = fixture.Build();
  fixture.view_model.controls.controls[2].value_now = 0.75;
  fixture.view_model.focus.target = ControlId::kVolume;
  const AccessibilityTree second = fixture.Build();

  EXPECT_EQ(first.nodes.front().children, second.nodes.front().children);
  EXPECT_EQ(second.focus,
            std::optional<std::uint32_t>(IdOf(ControlId::kVolume)));
  EXPECT_FALSE(second.Find(IdOf(ControlId::kPlayPause))->focused);
}

TEST(AccessibilityTreeTest, HiddenChromeKeepsControlsButMarksThemOffscreen) {
  Fixture fixture;
  fixture.view_model.modes.chrome_visible = false;
  fixture.view_model.controls.controls[1].visible = false;
  const AccessibilityTree tree = fixture.Build();

  EXPECT_EQ(tree.Find(IdOf(ControlId::kMute)), nullptr);
  const AccessibleNode* play = tree.Find(IdOf(ControlId::kPlayPause));
  ASSERT_NE(play, nullptr);
  EXPECT_TRUE(play->offscreen);
}

TEST(AccessibilityTreeTest, DisabledControlsOfferNoPress) {
  Fixture fixture;
  fixture.view_model.controls.controls[0].enabled = false;
  const AccessibilityTree tree = fixture.Build();

  const AccessibleNode* play = tree.Find(IdOf(ControlId::kPlayPause));
  ASSERT_NE(play, nullptr);
  EXPECT_FALSE(play->enabled);
  EXPECT_FALSE(play->Supports(AccessibleAction::kPress));
  EXPECT_FALSE(IntentForAction(tree, play->id, AccessibleAction::kPress));
}

TEST(AccessibilityTreeTest, ActionsMapToMachineIntents) {
  const Fixture fixture;
  const AccessibilityTree tree = fixture.Build();

  const auto press = IntentForAction(tree, IdOf(ControlId::kPlayPause),
                                     AccessibleAction::kPress);
  ASSERT_TRUE(press.has_value());
  ASSERT_TRUE(std::holds_alternative<umbra::ui::Activate>(*press));
  EXPECT_EQ(std::get<umbra::ui::Activate>(*press).id, ControlId::kPlayPause);

  const auto focus =
      IntentForAction(tree, IdOf(ControlId::kVolume), AccessibleAction::kFocus);
  ASSERT_TRUE(focus.has_value());
  EXPECT_EQ(std::get<umbra::ui::FocusControl>(*focus).id, ControlId::kVolume);

  const auto forward = IntentForAction(tree, IdOf(ControlId::kSeekBar),
                                       AccessibleAction::kIncrement);
  ASSERT_TRUE(forward.has_value());
  EXPECT_EQ(std::get<umbra::ui::SeekSteps>(*forward).steps, 1);

  const auto quieter = IntentForAction(tree, IdOf(ControlId::kVolume),
                                       AccessibleAction::kDecrement);
  ASSERT_TRUE(quieter.has_value());
  EXPECT_EQ(std::get<umbra::ui::VolumeSteps>(*quieter).steps, -1);

  const auto seek = IntentForValue(tree, IdOf(ControlId::kSeekBar), 0.5);
  ASSERT_TRUE(seek.has_value());
  EXPECT_DOUBLE_EQ(std::get<umbra::ui::SeekToFraction>(*seek).fraction, 0.5);

  const auto loud = IntentForValue(tree, IdOf(ControlId::kVolume), 4.0);
  ASSERT_TRUE(loud.has_value());
  EXPECT_DOUBLE_EQ(std::get<umbra::ui::SetVolume>(*loud).volume, 1.0);

  EXPECT_FALSE(IntentForValue(tree, IdOf(ControlId::kPlayPause), 0.5));
  EXPECT_FALSE(IntentForAction(tree, 0xFFFF, AccessibleAction::kPress));
}

TEST(AccessibilityTreeTest, OpenMenuExposesItemsAndTakesFocus) {
  Fixture fixture;
  auto root = std::make_shared<MenuNode>();
  MenuNode quality;
  quality.label_key = "menu.quality";
  quality.kind = MenuItemKind::kSubmenu;
  MenuNode automatic;
  automatic.kind = MenuItemKind::kChoice;
  automatic.selected = true;
  MenuNode high;
  high.kind = MenuItemKind::kChoice;
  quality.children = {automatic, high};
  root->children = {quality};
  fixture.view_model.menu.open = true;
  fixture.view_model.menu.root = root;
  fixture.view_model.menu.path = {0};
  fixture.view_model.menu.highlighted = 1;

  MenuLayout menu;
  menu.panel = Rect{300, 100, 160, 120};
  MenuRowLayout header;
  header.header = true;
  header.label.text = "Quality";
  MenuRowLayout first;
  first.item = 0;
  first.selected = true;
  first.label.text = "Auto";
  MenuRowLayout second;
  second.item = 1;
  second.highlighted = true;
  second.label.text = "1080p";
  menu.rows = {header, first, second};
  fixture.layout.menu = menu;

  const AccessibilityTree tree = fixture.Build();
  const AccessibleNode* container = tree.Find(kAccessibleMenuId);
  ASSERT_NE(container, nullptr);
  EXPECT_EQ(container->role, AccessibleRole::kMenu);
  EXPECT_EQ(container->name, "Quality");
  EXPECT_EQ(container->children.size(), 3U);

  const AccessibleNode* chosen = tree.Find(kAccessibleMenuItemBase);
  ASSERT_NE(chosen, nullptr);
  EXPECT_EQ(chosen->role, AccessibleRole::kMenuItemRadio);
  EXPECT_EQ(chosen->checked, std::optional<bool>(true));
  EXPECT_EQ(chosen->position, std::optional<std::uint32_t>(1));
  EXPECT_EQ(chosen->set_size, std::optional<std::uint32_t>(2));

  EXPECT_EQ(tree.focus,
            std::optional<std::uint32_t>(kAccessibleMenuItemBase + 1));
  EXPECT_FALSE(tree.Find(IdOf(ControlId::kPlayPause))->focused);

  const auto pick = IntentForAction(tree, kAccessibleMenuItemBase + 1,
                                    AccessibleAction::kPress);
  ASSERT_TRUE(pick.has_value());
  EXPECT_EQ(std::get<umbra::ui::MenuPick>(*pick).index, 1U);

  const auto back =
      IntentForAction(tree, kAccessibleMenuHeaderId, AccessibleAction::kPress);
  ASSERT_TRUE(back.has_value());
  EXPECT_TRUE(std::holds_alternative<umbra::ui::MenuBack>(*back));
}

TEST(AccessibilityTreeTest, TheTwoColumnsOfAListKeepTheirOwnRows) {
  Fixture fixture;
  MenuNode automatic;
  automatic.kind = MenuItemKind::kChoice;
  automatic.selected = true;
  MenuNode high = automatic;
  high.selected = false;
  MenuNode quality;
  quality.kind = MenuItemKind::kSubmenu;
  quality.children = {automatic, high};
  MenuNode speed = quality;
  speed.children = {high, high, automatic};
  auto root = std::make_shared<MenuNode>();
  root->children = {quality, speed};
  fixture.view_model.menu.open = true;
  fixture.view_model.menu.root = root;
  fixture.view_model.menu.category = 1;
  const auto target = [&root](const MenuNode& node) {
    return std::shared_ptr<const MenuNode>(root, &node);
  };

  MenuLayout menu;
  menu.look = MenuPanelLook{.kind = MenuLookKind::kList};
  for (const std::size_t index : {0U, 1U}) {
    MenuRowLayout row;
    row.category = true;
    row.item = static_cast<std::int32_t>(index);
    row.selected = index == 1;
    row.highlighted = index == 1;
    row.target = target(root->children[index]);
    menu.rows.push_back(row);
  }
  for (const std::size_t index : {0U, 1U, 2U}) {
    MenuRowLayout row;
    row.item = static_cast<std::int32_t>(index);
    row.target = target(root->children[1].children[index]);
    menu.rows.push_back(row);
  }
  fixture.layout.menu = menu;

  const AccessibilityTree tree = fixture.Build();
  const AccessibleNode* container = tree.Find(kAccessibleMenuId);
  ASSERT_NE(container, nullptr);
  EXPECT_EQ(container->children,
            (std::vector<std::uint32_t>{
                kAccessibleMenuCategoryBase, kAccessibleMenuCategoryBase + 1,
                kAccessibleMenuItemBase, kAccessibleMenuItemBase + 1,
                kAccessibleMenuItemBase + 2}));
  const AccessibleNode* hidden = tree.Find(kAccessibleMenuCategoryBase);
  const AccessibleNode* shown = tree.Find(kAccessibleMenuCategoryBase + 1);
  const AccessibleNode* last = tree.Find(kAccessibleMenuItemBase + 2);
  ASSERT_NE(hidden, nullptr);
  ASSERT_NE(shown, nullptr);
  ASSERT_NE(last, nullptr);
  EXPECT_EQ(hidden->expanded, std::optional<bool>(false));
  EXPECT_EQ(shown->expanded, std::optional<bool>(true));
  EXPECT_EQ(shown->set_size, std::optional<std::uint32_t>(2));
  EXPECT_EQ(last->role, AccessibleRole::kMenuItemRadio);
  EXPECT_EQ(last->checked, std::optional<bool>(true));
  EXPECT_EQ(last->position, std::optional<std::uint32_t>(3));
  EXPECT_EQ(last->set_size, std::optional<std::uint32_t>(3));
  EXPECT_EQ(tree.focus,
            std::optional<std::uint32_t>(kAccessibleMenuCategoryBase + 1));

  const auto pick = IntentForAction(tree, kAccessibleMenuCategoryBase,
                                    AccessibleAction::kPress);
  ASSERT_TRUE(pick.has_value());
  EXPECT_EQ(std::get<umbra::ui::MenuPick>(*pick).index, 0U);
  EXPECT_EQ(std::get<umbra::ui::MenuPick>(*pick).presented_item.get(),
            root->children.data());
}

TEST(AccessibilityTreeTest, AMenuRowThatNamesItsActionHasNoCheckedState) {
  for (const bool command : {false, true}) {
    Fixture fixture;
    auto root = std::make_shared<MenuNode>();
    MenuNode mute;
    mute.kind = MenuItemKind::kToggle;
    root->children = {mute};
    fixture.view_model.menu.open = true;
    fixture.view_model.menu.root = root;
    MenuLayout menu;
    MenuRowLayout row;
    row.item = 0;
    row.command = command;
    row.label.text = "Unmute";
    menu.rows = {row};
    fixture.layout.menu = menu;
    const AccessibilityTree tree = fixture.Build();
    const AccessibleNode* node = tree.Find(kAccessibleMenuItemBase);
    ASSERT_NE(node, nullptr);
    EXPECT_EQ(node->role, command ? AccessibleRole::kMenuItem
                                  : AccessibleRole::kMenuItemCheckbox);
    EXPECT_EQ(node->checked.has_value(), !command);
    EXPECT_FALSE(node->expanded.has_value());
  }
}

TEST(AccessibilityTreeTest, ErrorPanelIsAnAlertAndSpinnerMarksTheRootBusy) {
  Fixture fixture;
  fixture.view_model.modes.spinner = true;
  fixture.view_model.modes.error = umbra::ui::ErrorPanel{};
  ErrorLayout error;
  error.panel = Rect{100, 80, 280, 120};
  error.heading = "Playback failed";
  error.advice = "The stream could not load.";
  error.code = "LUX-8003";
  error.buttons.push_back(ErrorButton{.action = ErrorAction::kCopy,
                                      .hit = Rect{200, 120, 80, 40},
                                      .text = Text("LUX-8003")});
  error.focus = ErrorAction::kCopy;
  fixture.layout.error = error;
  const AccessibilityTree tree = fixture.Build();

  EXPECT_TRUE(tree.nodes.front().busy);
  const AccessibleNode* alert = tree.Find(kAccessibleErrorId);
  ASSERT_NE(alert, nullptr);
  EXPECT_EQ(alert->role, AccessibleRole::kAlert);
  EXPECT_EQ(alert->name, "Playback failed");
  EXPECT_EQ(alert->description, "The stream could not load.");
  const std::uint32_t copy_id = kAccessibleErrorActionBase +
                                static_cast<std::uint32_t>(ErrorAction::kCopy);
  const AccessibleNode* copy = tree.Find(copy_id);
  ASSERT_NE(copy, nullptr);
  EXPECT_TRUE(copy->focused);
  EXPECT_TRUE(copy->Supports(AccessibleAction::kPress));
  EXPECT_EQ(copy->name, "LUX-8003, copy");
}

TEST(AccessibilityTreeTest, AnnouncementsResolveOnceInOrder) {
  Fixture fixture;
  fixture.view_model.announcements.queue = {
      Spoken(1, "announce.pause", Politeness::kPolite),
      Spoken(2, "announce.play", Politeness::kAssertive)};

  const AccessibilityTree all = fixture.Build();
  ASSERT_EQ(all.announcements.size(), 2U);
  EXPECT_EQ(all.announcements[1].text, "Playing");
  EXPECT_EQ(all.announcements[1].politeness, Politeness::kAssertive);

  const AccessibilityTree newer = fixture.Build(1);
  ASSERT_EQ(newer.announcements.size(), 1U);
  EXPECT_EQ(newer.announcements[0].sequence, 2U);
  EXPECT_TRUE(fixture.Build(2).announcements.empty());
}

TEST(AccessibilityTreeTest, AdBreakAddsAStatusNode) {
  Fixture fixture;
  fixture.view_model.modes.ad_active = true;
  fixture.layout.ad_position = Text("Ad 1 of 2");
  fixture.layout.ad_countdown = Text("0:12");
  const AccessibilityTree tree = fixture.Build();

  const AccessibleNode* status = tree.Find(kAccessibleAdStatusId);
  ASSERT_NE(status, nullptr);
  EXPECT_EQ(status->role, AccessibleRole::kStatus);
  EXPECT_EQ(status->name, "Ad 1 of 2");
  EXPECT_EQ(status->value_text, "0:12");
}

}
}
