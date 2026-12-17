#include "lux/desktop_ui/accessibility_update.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/geometry.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using Ids = std::vector<std::uint32_t>;

constexpr std::uint32_t kPlay = kAccessibleControlBase + 1;
constexpr std::uint32_t kSeek = kAccessibleControlBase + 2;

AccessibleNode Node(std::uint32_t id, AccessibleRole role, std::string name) {
  AccessibleNode node;
  node.id = id;
  node.role = role;
  node.name = std::move(name);
  node.focusable = role != AccessibleRole::kGroup;
  return node;
}

AccessibilityTree Player() {
  AccessibilityTree tree;
  AccessibleNode root = Node(kAccessibleRootId, AccessibleRole::kGroup, "");
  root.bounds = Rect{0, 0, 480, 300};
  root.children = {kPlay, kSeek};
  AccessibleNode play = Node(kPlay, AccessibleRole::kButton, "Play");
  play.bounds = Rect{0, 260, 40, 40};
  play.actions = static_cast<std::uint8_t>(AccessibleAction::kPress);
  AccessibleNode seek = Node(kSeek, AccessibleRole::kSlider, "Seek");
  seek.bounds = Rect{40, 260, 400, 40};
  seek.value_min = 0;
  seek.value_max = 1;
  seek.value_now = 0.25;
  seek.value_text = "0:15 of 1:00";
  tree.nodes = {root, play, seek};
  tree.focus = kPlay;
  return tree;
}

AccessibleNode& At(AccessibilityTree& tree, std::uint32_t id) {
  for (AccessibleNode& node : tree.nodes) {
    if (node.id == id) {
      return node;
    }
  }
  ADD_FAILURE() << "no node " << id;
  return tree.nodes.front();
}

Ids ChangedIds(const AccessibilityUpdate& update) {
  Ids ids;
  ids.reserve(update.changed.size());
  for (const AccessibleNodeChange& change : update.changed) {
    ids.push_back(change.id);
  }
  return ids;
}

TEST(AccessibilityUpdateTest, TheFirstTreeAddsEveryNodeInTreeOrder) {
  const AccessibilityTree tree = Player();
  const AccessibilityUpdate update = DiffAccessibilityTrees(nullptr, tree);
  EXPECT_EQ(update.added, (Ids{kAccessibleRootId, kPlay, kSeek}));
  EXPECT_TRUE(update.removed.empty());
  EXPECT_TRUE(update.changed.empty());
  EXPECT_TRUE(update.focus_changed);
  EXPECT_EQ(update.focus, kPlay);
}

TEST(AccessibilityUpdateTest, AnUnchangedTreeGivesAnEmptyUpdate) {
  const AccessibilityTree tree = Player();
  const AccessibilityUpdate update = DiffAccessibilityTrees(&tree, Player());
  EXPECT_TRUE(update.Empty());
  EXPECT_EQ(update.focus, kPlay);
}

TEST(AccessibilityUpdateTest, EachKindOfChangeIsReportedOnItsNode) {
  const AccessibilityTree before = Player();
  AccessibilityTree after = Player();
  At(after, kPlay).name = "Pause";
  At(after, kSeek).value_now = 0.5;
  At(after, kSeek).value_text = "0:30 of 1:00";
  At(after, kAccessibleRootId).busy = true;
  const AccessibilityUpdate update = DiffAccessibilityTrees(&before, after);
  EXPECT_EQ(ChangedIds(update), (Ids{kAccessibleRootId, kPlay, kSeek}));
  EXPECT_EQ(update.changed[0].changes,
            static_cast<std::uint8_t>(AccessibleChange::kState));
  EXPECT_EQ(update.changed[1].changes,
            static_cast<std::uint8_t>(AccessibleChange::kName));
  EXPECT_EQ(update.changed[2].changes,
            static_cast<std::uint8_t>(AccessibleChange::kValue));
  EXPECT_FALSE(update.focus_changed);
}

TEST(AccessibilityUpdateTest, BoundsDescriptionActionsAndStateAreSeparate) {
  const AccessibilityTree before = Player();
  AccessibilityTree after = Player();
  AccessibleNode& play = At(after, kPlay);
  play.bounds = Rect{0, 250, 40, 40};
  play.description = "Starts playback";
  play.actions = 0;
  play.pressed = true;
  const AccessibilityUpdate update = DiffAccessibilityTrees(&before, after);
  ASSERT_EQ(update.changed.size(), 1U);
  const AccessibleNodeChange& change = update.changed.front();
  EXPECT_TRUE(change.Has(AccessibleChange::kBounds));
  EXPECT_TRUE(change.Has(AccessibleChange::kDescription));
  EXPECT_TRUE(change.Has(AccessibleChange::kActions));
  EXPECT_TRUE(change.Has(AccessibleChange::kState));
  EXPECT_FALSE(change.Has(AccessibleChange::kName));
  EXPECT_FALSE(change.Has(AccessibleChange::kValue));
  EXPECT_FALSE(change.Has(AccessibleChange::kChildren));
}

TEST(AccessibilityUpdateTest, OpeningAndClosingTheMenuAddsAndRemovesItsNodes) {
  const AccessibilityTree closed = Player();
  AccessibilityTree open = Player();
  At(open, kAccessibleRootId).children.push_back(kAccessibleMenuId);
  AccessibleNode menu = Node(kAccessibleMenuId, AccessibleRole::kMenu, "");
  menu.children = {kAccessibleMenuItemBase};
  AccessibleNode item =
      Node(kAccessibleMenuItemBase, AccessibleRole::kMenuItem, "Quality");
  item.position = 1;
  item.set_size = 1;
  open.nodes.push_back(menu);
  open.nodes.push_back(item);
  open.focus = kAccessibleMenuItemBase;

  const AccessibilityUpdate opened = DiffAccessibilityTrees(&closed, open);
  EXPECT_EQ(opened.added, (Ids{kAccessibleMenuId, kAccessibleMenuItemBase}));
  EXPECT_EQ(ChangedIds(opened), (Ids{kAccessibleRootId}));
  EXPECT_TRUE(opened.changed.front().Has(AccessibleChange::kChildren));
  EXPECT_TRUE(opened.focus_changed);
  EXPECT_EQ(opened.focus, kAccessibleMenuItemBase);

  const AccessibilityUpdate dismissed = DiffAccessibilityTrees(&open, closed);
  EXPECT_EQ(dismissed.removed,
            (Ids{kAccessibleMenuId, kAccessibleMenuItemBase}));
  EXPECT_TRUE(dismissed.added.empty());
  EXPECT_TRUE(dismissed.focus_changed);
  EXPECT_EQ(dismissed.focus, kPlay);
}

TEST(AccessibilityUpdateTest, ARoleChangeReplacesTheNodeAndItsFocus) {
  const AccessibilityTree before = Player();
  AccessibilityTree after = Player();
  At(after, kPlay).role = AccessibleRole::kToggleButton;
  At(after, kPlay).pressed = false;
  const AccessibilityUpdate update = DiffAccessibilityTrees(&before, after);
  EXPECT_EQ(update.removed, (Ids{kPlay}));
  EXPECT_EQ(update.added, (Ids{kPlay}));
  EXPECT_TRUE(update.changed.empty());
  EXPECT_TRUE(update.focus_changed);
  EXPECT_EQ(update.focus, kPlay);
}

TEST(AccessibilityUpdateTest, LosingFocusIsAFocusChange) {
  const AccessibilityTree before = Player();
  AccessibilityTree after = Player();
  after.focus.reset();
  const AccessibilityUpdate update = DiffAccessibilityTrees(&before, after);
  EXPECT_TRUE(update.focus_changed);
  EXPECT_EQ(update.focus, std::nullopt);
  EXPECT_TRUE(update.changed.empty());
}

TEST(AccessibilityUpdateTest, EachAnnouncementIsPostedOnceInSequenceOrder) {
  AccessibilityTree first = Player();
  first.announcements = {{.sequence = 4,
                          .text = "Paused",
                          .politeness = umbra::ui::Politeness::kPolite}};
  const AccessibilityUpdate initial = DiffAccessibilityTrees(nullptr, first);
  ASSERT_EQ(initial.announcements.size(), 1U);
  EXPECT_EQ(initial.announced_through, 4U);

  AccessibilityTree second = Player();
  second.announcements = {{.sequence = 6,
                           .text = "Playback error",
                           .politeness = umbra::ui::Politeness::kAssertive},
                          {.sequence = 4,
                           .text = "Paused",
                           .politeness = umbra::ui::Politeness::kPolite},
                          {.sequence = 5,
                           .text = "Playing",
                           .politeness = umbra::ui::Politeness::kPolite}};
  const AccessibilityUpdate next = DiffAccessibilityTrees(&first, second);
  ASSERT_EQ(next.announcements.size(), 2U);
  EXPECT_EQ(next.announcements[0].text, "Playing");
  EXPECT_EQ(next.announcements[1].text, "Playback error");
  EXPECT_EQ(next.announcements[1].politeness,
            umbra::ui::Politeness::kAssertive);
  EXPECT_EQ(next.announced_through, 6U);
  EXPECT_FALSE(next.Empty());

  const AccessibilityUpdate repeat = DiffAccessibilityTrees(&second, second);
  EXPECT_TRUE(repeat.announcements.empty());
  EXPECT_EQ(repeat.announced_through, 6U);
  EXPECT_TRUE(repeat.Empty());
}

}
}
