#include "lux/desktop_ui/accessibility_bridge_mac.h"

#import <AppKit/AppKit.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/accessibility_update.h"
#include "lux/desktop_ui/geometry.h"

namespace lux::desktop_ui {
namespace {

constexpr std::uint32_t kPlay = kAccessibleControlBase + 1;
constexpr std::uint32_t kSeek = kAccessibleControlBase + 2;
constexpr std::uint32_t kMute = kAccessibleControlBase + 3;

constexpr std::uint8_t Actions(std::initializer_list<AccessibleAction> actions) {
  std::uint8_t bits = 0;
  for (const AccessibleAction action : actions) {
    bits |= static_cast<std::uint8_t>(action);
  }
  return bits;
}

bool Same(id actual, id expected) { return actual == expected || [actual isEqual:expected]; }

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
  play.actions = Actions({AccessibleAction::kFocus, AccessibleAction::kPress});
  play.focused = true;
  AccessibleNode seek = Node(kSeek, AccessibleRole::kSlider, "Seek");
  seek.bounds = Rect{40, 260, 400, 40};
  seek.value_min = 0;
  seek.value_max = 1;
  seek.value_now = 0.25;
  seek.value_text = "0:15 of 1:00";
  seek.actions = Actions({AccessibleAction::kFocus, AccessibleAction::kIncrement,
                          AccessibleAction::kDecrement, AccessibleAction::kSetValue});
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

class AccessibilityBridgeMacTest : public testing::Test {
 protected:
  void Apply(const AccessibilityTree& tree) {
    bridge_->Apply(tree,
                   DiffAccessibilityTrees(previous_.has_value() ? &*previous_ : nullptr, tree));
    previous_ = tree;
  }

  [[nodiscard]] id Root() const { return view_.accessibilityChildren.lastObject; }

  [[nodiscard]] id Child(NSUInteger index) const {
    NSArray* const children = [Root() accessibilityChildren];
    return index < children.count ? children[index] : nil;
  }

  NSView* view_ = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 480, 300)];
  std::vector<AccessibilityRequest> requests_;
  std::unique_ptr<AccessibilityBridge> bridge_ = CreateViewAccessibilityBridge(
      view_, [this](const AccessibilityRequest& request) { requests_.push_back(request); });
  std::optional<AccessibilityTree> previous_;
};

TEST_F(AccessibilityBridgeMacTest, TheViewExposesRolesNamesAndValues) {
  ASSERT_NE(bridge_, nullptr);
  Apply(Player());
  id const root = Root();
  ASSERT_NE(root, nil);
  EXPECT_TRUE(Same([root accessibilityRole], NSAccessibilityGroupRole));
  EXPECT_TRUE([root accessibilityParent] == view_);
  ASSERT_EQ([[root accessibilityChildren] count], 2U);

  id const play = Child(0);
  EXPECT_TRUE(Same([play accessibilityRole], NSAccessibilityButtonRole));
  EXPECT_TRUE(Same([play accessibilityLabel], @"Play"));
  EXPECT_TRUE([play accessibilityParent] == root);
  EXPECT_TRUE([play isAccessibilityFocused]);

  id const seek = Child(1);
  EXPECT_TRUE(Same([seek accessibilityRole], NSAccessibilitySliderRole));
  EXPECT_TRUE(Same([seek accessibilityLabel], @"Seek"));
  EXPECT_TRUE(Same([seek accessibilityValue], @0.25));
  EXPECT_TRUE(Same([seek accessibilityMinValue], @0));
  EXPECT_TRUE(Same([seek accessibilityMaxValue], @1));
  EXPECT_TRUE(Same([seek accessibilityValueDescription], @"0:15 of 1:00"));
  EXPECT_FALSE([seek isAccessibilityFocused]);
}

TEST_F(AccessibilityBridgeMacTest, ToggleButtonsReportTheirPressedState) {
  AccessibilityTree tree = Player();
  AccessibleNode mute = Node(kMute, AccessibleRole::kToggleButton, "Mute");
  mute.pressed = true;
  mute.actions = Actions({AccessibleAction::kPress});
  tree.nodes.push_back(mute);
  At(tree, kAccessibleRootId).children.push_back(kMute);
  Apply(tree);
  id const element = Child(2);
  EXPECT_TRUE(Same([element accessibilityRole], NSAccessibilityCheckBoxRole));
  EXPECT_TRUE(Same([element accessibilitySubrole], NSAccessibilityToggleSubrole));
  EXPECT_TRUE(Same([element accessibilityValue], @1));
}

TEST_F(AccessibilityBridgeMacTest, FramesFollowTheLayoutInTheViewsCoordinates) {
  Apply(Player());
  EXPECT_TRUE(NSEqualRects([Child(0) accessibilityFrame], NSMakeRect(0, 0, 40, 40)));
  EXPECT_TRUE(NSEqualRects([Child(1) accessibilityFrame], NSMakeRect(40, 0, 400, 40)));
}

TEST_F(AccessibilityBridgeMacTest, PressesAndStepsBecomeRequests) {
  Apply(Player());
  id const play = Child(0);
  id const seek = Child(1);

  EXPECT_TRUE([play isAccessibilitySelectorAllowed:@selector(accessibilityPerformPress)]);
  EXPECT_FALSE([play isAccessibilitySelectorAllowed:@selector(accessibilityPerformIncrement)]);
  EXPECT_TRUE([seek isAccessibilitySelectorAllowed:@selector(accessibilityPerformIncrement)]);
  EXPECT_TRUE([seek isAccessibilitySelectorAllowed:@selector(setAccessibilityValue:)]);

  EXPECT_TRUE([play accessibilityPerformPress]);
  EXPECT_FALSE([play accessibilityPerformIncrement]);
  EXPECT_TRUE([seek accessibilityPerformIncrement]);
  EXPECT_TRUE([seek accessibilityPerformDecrement]);
  [seek setAccessibilityValue:@0.5];

  const std::vector<AccessibilityRequest> expected = {
      {.id = kPlay, .action = AccessibleAction::kPress, .value = std::nullopt},
      {.id = kSeek, .action = AccessibleAction::kIncrement, .value = std::nullopt},
      {.id = kSeek, .action = AccessibleAction::kDecrement, .value = std::nullopt},
      {.id = kSeek, .action = AccessibleAction::kSetValue, .value = 0.5}};
  EXPECT_EQ(requests_, expected);
  EXPECT_TRUE(Same([seek accessibilityValue], @0.25));
}

TEST_F(AccessibilityBridgeMacTest, FocusFromTheScreenReaderIsARequest) {
  Apply(Player());
  id const seek = Child(1);
  [seek setAccessibilityFocused:YES];
  ASSERT_EQ(requests_.size(), 1U);
  EXPECT_EQ(requests_[0].id, kSeek);
  EXPECT_EQ(requests_[0].action, AccessibleAction::kFocus);
  EXPECT_FALSE([seek isAccessibilityFocused]);

  AccessibilityTree moved = Player();
  At(moved, kPlay).focused = false;
  At(moved, kSeek).focused = true;
  moved.focus = kSeek;
  Apply(moved);
  EXPECT_TRUE(Child(1) == seek);
  EXPECT_TRUE([seek isAccessibilityFocused]);
  EXPECT_FALSE([Child(0) isAccessibilityFocused]);
}

TEST_F(AccessibilityBridgeMacTest, ChangedValuesUpdateTheSameElement) {
  Apply(Player());
  id const seek = Child(1);
  AccessibilityTree later = Player();
  At(later, kSeek).value_now = 0.5;
  At(later, kSeek).value_text = "0:30 of 1:00";
  Apply(later);
  EXPECT_TRUE(Child(1) == seek);
  EXPECT_TRUE(Same([seek accessibilityValue], @0.5));
  EXPECT_TRUE(Same([seek accessibilityValueDescription], @"0:30 of 1:00"));
}

TEST_F(AccessibilityBridgeMacTest, RemovedNodesLeaveTheTreeAndStopRequesting) {
  Apply(Player());
  id const seek = Child(1);
  AccessibilityTree without = Player();
  std::erase_if(without.nodes, [](const AccessibleNode& node) { return node.id == kSeek; });
  At(without, kAccessibleRootId).children = {kPlay};
  Apply(without);
  EXPECT_EQ([[Root() accessibilityChildren] count], 1U);
  EXPECT_FALSE([seek accessibilityPerformIncrement]);
  EXPECT_TRUE(requests_.empty());
}

TEST_F(AccessibilityBridgeMacTest, DestroyingTheBridgeRestoresTheView) {
  Apply(Player());
  id const play = Child(0);
  bridge_.reset();
  EXPECT_EQ(view_.accessibilityChildren.count, 0U);
  EXPECT_FALSE([play accessibilityPerformPress]);
  EXPECT_TRUE(requests_.empty());
}

TEST(AccessibilityBridgeMacFactoryTest, NoViewGivesNoBridge) {
  EXPECT_EQ(CreateViewAccessibilityBridge(nil, {}), nullptr);
  EXPECT_EQ(CreatePlatformAccessibilityBridge(nullptr, {}), nullptr);
}

}
}
