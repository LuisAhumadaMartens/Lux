#include "lux/desktop_ui/accessibility_publisher.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/accessibility_update.h"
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
using umbra::ui::Politeness;

struct Applied {
  AccessibilityTree tree;
  AccessibilityUpdate update;
};

class RecordingBridge final : public AccessibilityBridge {
 public:
  explicit RecordingBridge(std::shared_ptr<std::vector<Applied>> applied)
      : applied_(std::move(applied)) {}

  void Apply(const AccessibilityTree& tree,
             const AccessibilityUpdate& update) override {
    applied_->push_back(Applied{.tree = tree, .update = update});
  }

 private:
  std::shared_ptr<std::vector<Applied>> applied_;
};

std::uint32_t IdOf(ControlId id) {
  return kAccessibleControlBase + static_cast<std::uint32_t>(id);
}

struct Fixture {
  umbra::ui::ViewModel view_model;
  Layout layout;
  StringCatalogue catalogue;
  std::shared_ptr<std::vector<Applied>> applied =
      std::make_shared<std::vector<Applied>>();
  AccessibilityPublisher publisher{std::make_unique<RecordingBridge>(applied)};

  Fixture() {
    view_model.modes.chrome_visible = true;
    layout.viewport = Size{480, 300};
    ControlView play;
    play.id = ControlId::kPlayPause;
    play.kind = ControlKind::kButton;
    play.visible = true;
    play.enabled = true;
    play.focusable = true;
    play.label_key = "control.play";
    ControlView seek = play;
    seek.id = ControlId::kSeekBar;
    seek.kind = ControlKind::kSlider;
    seek.role = umbra::ui::Role::kSlider;
    seek.label_key = "control.seek";
    seek.value_min = 0;
    seek.value_max = 1;
    seek.value_now = 0.25;
    view_model.controls.controls = {play, seek};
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

  bool Publish() { return publisher.Publish(view_model, layout, catalogue); }

  ControlView& Seek() { return view_model.controls.controls[1]; }
};

umbra::ui::Announcement Spoken(std::uint64_t sequence, std::string key) {
  umbra::ui::Announcement announcement;
  announcement.sequence = sequence;
  announcement.key = std::move(key);
  announcement.politeness = Politeness::kPolite;
  return announcement;
}

TEST(AccessibilityPublisherTest, TheFirstFrameSendsTheWholeTree) {
  Fixture fixture;
  EXPECT_TRUE(fixture.Publish());
  ASSERT_EQ(fixture.applied->size(), 1U);
  const Applied& first = fixture.applied->front();
  EXPECT_EQ(first.update.added.size(), first.tree.nodes.size());
  EXPECT_NE(first.tree.Find(IdOf(ControlId::kSeekBar)), nullptr);
  EXPECT_TRUE(first.update.focus_changed);
  EXPECT_EQ(first.update.focus, IdOf(ControlId::kPlayPause));
  ASSERT_NE(fixture.publisher.Tree(), nullptr);
  EXPECT_EQ(fixture.publisher.Tree()->nodes.size(), first.tree.nodes.size());
}

TEST(AccessibilityPublisherTest, AnUnchangedFrameSendsNothing) {
  Fixture fixture;
  ASSERT_TRUE(fixture.Publish());
  EXPECT_FALSE(fixture.Publish());
  EXPECT_EQ(fixture.applied->size(), 1U);
}

TEST(AccessibilityPublisherTest, AMovedSliderIsSentAsAValueChange) {
  Fixture fixture;
  ASSERT_TRUE(fixture.Publish());
  fixture.Seek().value_now = 0.5;
  EXPECT_TRUE(fixture.Publish());
  ASSERT_EQ(fixture.applied->size(), 2U);
  const AccessibilityUpdate& update = fixture.applied->back().update;
  EXPECT_TRUE(update.added.empty());
  ASSERT_EQ(update.changed.size(), 1U);
  EXPECT_EQ(update.changed[0].id, IdOf(ControlId::kSeekBar));
  EXPECT_TRUE(update.changed[0].Has(AccessibleChange::kValue));
}

TEST(AccessibilityPublisherTest, EachAnnouncementIsSentOnce) {
  Fixture fixture;
  fixture.view_model.announcements.queue = {Spoken(1, "announce.pause")};
  ASSERT_TRUE(fixture.Publish());
  ASSERT_EQ(fixture.applied->back().update.announcements.size(), 1U);
  EXPECT_EQ(fixture.applied->back().update.announcements[0].text, "Paused");

  EXPECT_FALSE(fixture.Publish());
  EXPECT_FALSE(fixture.Publish());

  fixture.view_model.announcements.queue.push_back(Spoken(2, "announce.play"));
  ASSERT_TRUE(fixture.Publish());
  ASSERT_EQ(fixture.applied->size(), 2U);
  const AccessibilityUpdate& update = fixture.applied->back().update;
  ASSERT_EQ(update.announcements.size(), 1U);
  EXPECT_EQ(update.announcements[0].sequence, 2U);
  EXPECT_EQ(update.announcements[0].text, "Playing");
}

TEST(AccessibilityPublisherTest, RequestsBecomeIntentsForThePublishedTree) {
  Fixture fixture;
  const AccessibilityRequest press{.id = IdOf(ControlId::kPlayPause),
                                   .action = AccessibleAction::kPress,
                                   .value = std::nullopt};
  EXPECT_FALSE(fixture.publisher.Resolve(press).has_value());

  ASSERT_TRUE(fixture.Publish());
  const std::optional<umbra::ui::Intent> activate =
      fixture.publisher.Resolve(press);
  ASSERT_TRUE(activate.has_value());
  EXPECT_EQ(std::get<umbra::ui::Activate>(*activate).id, ControlId::kPlayPause);

  const std::optional<umbra::ui::Intent> seek =
      fixture.publisher.Resolve({.id = IdOf(ControlId::kSeekBar),
                                 .action = AccessibleAction::kSetValue,
                                 .value = 0.75});
  ASSERT_TRUE(seek.has_value());
  EXPECT_DOUBLE_EQ(std::get<umbra::ui::SeekToFraction>(*seek).fraction, 0.75);

  EXPECT_FALSE(fixture.publisher
                   .Resolve({.id = IdOf(ControlId::kSeekBar),
                             .action = AccessibleAction::kSetValue,
                             .value = std::nullopt})
                   .has_value());
  EXPECT_FALSE(fixture.publisher
                   .Resolve({.id = 0xFFFF,
                             .action = AccessibleAction::kPress,
                             .value = std::nullopt})
                   .has_value());
}

TEST(AccessibilityPublisherTest, WithoutABridgeTheTreeIsStillKept) {
  Fixture fixture;
  AccessibilityPublisher bare(nullptr);
  EXPECT_FALSE(
      bare.Publish(fixture.view_model, fixture.layout, fixture.catalogue));
  ASSERT_NE(bare.Tree(), nullptr);
  EXPECT_NE(bare.Tree()->Find(IdOf(ControlId::kPlayPause)), nullptr);
}

}
}
