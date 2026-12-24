#include "umbra/player/url_text_tracks.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "penumbra/interface/url_player_types.h"
#include "umbra/player/events.h"
#include "umbra/player/text_track.h"

namespace umbra::player::internal {
namespace {

constexpr size_t kBudget = 4096;

penumbra::UrlTrack Track(const std::string& id, bool selected = false) {
  return {.id = id,
          .label = "label " + id,
          .language = "en",
          .descriptive = false,
          .selected = selected};
}

class UrlTextTracksTest : public ::testing::Test {
 protected:
  UrlTextTracksTest()
      : mirror_(std::in_place, list_, [this](std::string_view id) {
          requests_.emplace_back(id);
          return accepts_;
        }) {
    subscription_ = list_.AddEventListener(
        [this](TextTrackListEventType type) { events_.push_back(type); });
  }

  void Sync(const std::vector<penumbra::UrlTrack>& reported) {
    mirror_->Sync(reported, kBudget);
  }

  [[nodiscard]] std::shared_ptr<TextTrack> Item(size_t index) const {
    return list_.item(index);
  }

  [[nodiscard]] std::vector<TextTrackMode> Modes() const {
    std::vector<TextTrackMode> modes;
    modes.reserve(list_.length());
    for (size_t index = 0; index < list_.length(); ++index) {
      modes.push_back(list_.item(index)->mode());
    }
    return modes;
  }

  [[nodiscard]] size_t Count(TextTrackListEventType type) const {
    size_t count = 0;
    for (const TextTrackListEventType event : events_) {
      count += event == type ? 1U : 0U;
    }
    return count;
  }

  TextTrackList list_;
  std::vector<std::string> requests_;
  std::vector<TextTrackListEventType> events_;
  bool accepts_ = true;
  std::optional<UrlTextTracks> mirror_;
  Subscription subscription_;
};

using ModeList = std::vector<TextTrackMode>;

constexpr TextTrackMode kShowing = TextTrackMode::kShowing;
constexpr TextTrackMode kHidden = TextTrackMode::kHidden;
constexpr TextTrackMode kDisabled = TextTrackMode::kDisabled;

TEST_F(UrlTextTracksTest, ListsThePlatformTracksWithItsSelectionShowing) {
  auto described = Track("b", true);
  described.descriptive = true;
  Sync({Track("a"), described});
  ASSERT_EQ(list_.length(), 2U);
  EXPECT_EQ(Item(0)->label(), "label a");
  EXPECT_EQ(Item(0)->language(), "en");
  EXPECT_EQ(Item(0)->kind(), TextTrackKind::kSubtitles);
  EXPECT_EQ(Item(1)->kind(), TextTrackKind::kDescriptions);
  EXPECT_EQ(Modes(), (ModeList{kDisabled, kShowing}));
  EXPECT_EQ(Count(TextTrackListEventType::kAddTrack), 2U);
  EXPECT_TRUE(requests_.empty());
}

TEST_F(UrlTextTracksTest, AnUnchangedDescriptionChangesNothing) {
  Sync({Track("a", true)});
  events_.clear();
  const auto first = Item(0);
  Sync({Track("a", true)});
  EXPECT_EQ(Item(0), first);
  EXPECT_TRUE(events_.empty());
}

TEST_F(UrlTextTracksTest, FollowsThePlatformSelectionUntilTheViewerChooses) {
  Sync({Track("a", true), Track("b")});
  events_.clear();
  Sync({Track("a"), Track("b", true)});
  EXPECT_EQ(Modes(), (ModeList{kDisabled, kShowing}));
  EXPECT_EQ(Count(TextTrackListEventType::kChange), 2U);
  EXPECT_TRUE(requests_.empty());
}

TEST_F(UrlTextTracksTest, ShowingATrackSelectsItAndDisablesTheOthers) {
  Sync({Track("a", true), Track("b")});
  events_.clear();
  Item(1)->set_mode(kShowing);
  EXPECT_EQ(requests_, std::vector<std::string>{"b"});
  EXPECT_EQ(Modes(), (ModeList{kDisabled, kShowing}));
  EXPECT_EQ(Count(TextTrackListEventType::kChange), 2U);
}

TEST_F(UrlTextTracksTest, ALateReportCannotUndoTheViewersChoice) {
  Sync({Track("a"), Track("b"), Track("c")});
  Item(1)->set_mode(kShowing);
  Item(2)->set_mode(kShowing);
  Sync({Track("a"), Track("b", true), Track("c")});
  EXPECT_EQ(Modes(), (ModeList{kDisabled, kDisabled, kShowing}));
  Sync({Track("a"), Track("b"), Track("c", true)});
  EXPECT_EQ(Modes(), (ModeList{kDisabled, kDisabled, kShowing}));
  EXPECT_EQ(requests_, (std::vector<std::string>{"b", "c"}));
}

TEST_F(UrlTextTracksTest, DisablingTheRenderedTrackDeselectsIt) {
  Sync({Track("a", true), Track("b")});
  Item(0)->set_mode(kDisabled);
  EXPECT_EQ(requests_, std::vector<std::string>{""});
  Sync({Track("a", true), Track("b")});
  EXPECT_EQ(Modes(), (ModeList{kDisabled, kDisabled}));
}

TEST_F(UrlTextTracksTest, AHiddenTrackIsNotRendered) {
  Sync({Track("a", true)});
  Item(0)->set_mode(kHidden);
  EXPECT_EQ(requests_, std::vector<std::string>{""});
  EXPECT_EQ(Item(0)->mode(), kHidden);
  Item(0)->set_mode(kShowing);
  EXPECT_EQ(requests_, (std::vector<std::string>{"", "a"}));
}

TEST_F(UrlTextTracksTest, ChangingATrackThatIsNotRenderedAsksForNothing) {
  Sync({Track("a", true), Track("b")});
  Item(1)->set_mode(kHidden);
  Item(1)->set_mode(kDisabled);
  EXPECT_TRUE(requests_.empty());
  EXPECT_EQ(Modes(), (ModeList{kShowing, kDisabled}));
}

TEST_F(UrlTextTracksTest, ARefusedSelectionRestoresThePreviousMode) {
  Sync({Track("a", true), Track("b")});
  accepts_ = false;
  events_.clear();
  Item(1)->set_mode(kShowing);
  EXPECT_EQ(Modes(), (ModeList{kShowing, kDisabled}));
  Item(0)->set_mode(kDisabled);
  EXPECT_EQ(Modes(), (ModeList{kShowing, kDisabled}));
  EXPECT_EQ(requests_, (std::vector<std::string>{"b", ""}));
  EXPECT_EQ(Count(TextTrackListEventType::kChange), 4U);
}

TEST_F(UrlTextTracksTest, ATrackThatAppearsLaterKeepsTheViewersChoice) {
  Sync({Track("a")});
  Item(0)->set_mode(kShowing);
  Sync({Track("a"), Track("b", true)});
  EXPECT_EQ(Modes(), (ModeList{kShowing, kDisabled}));
}

TEST_F(UrlTextTracksTest, ARelabelledTrackIsReplacedAndStaysChosen) {
  Sync({Track("a"), Track("b")});
  Item(1)->set_mode(kShowing);
  const auto before = Item(1);
  auto renamed = Track("b", true);
  renamed.label = "English";
  Sync({Track("a"), renamed});
  ASSERT_EQ(list_.length(), 2U);
  EXPECT_NE(Item(1), before);
  EXPECT_EQ(Item(1)->label(), "English");
  EXPECT_EQ(Item(1)->mode(), kShowing);
  requests_.clear();
  before->set_mode(kDisabled);
  EXPECT_TRUE(requests_.empty());
}

TEST_F(UrlTextTracksTest, ARemovedTrackLeavesTheList) {
  Sync({Track("a"), Track("b")});
  events_.clear();
  Sync({Track("b")});
  ASSERT_EQ(list_.length(), 1U);
  EXPECT_EQ(Item(0)->label(), "label b");
  EXPECT_EQ(Count(TextTrackListEventType::kRemoveTrack), 1U);
}

TEST_F(UrlTextTracksTest, ClearingRemovesOnlyItsTracksAndForgetsTheChoice) {
  list_.Add(std::make_shared<TextTrack>(TextTrackKind::kSubtitles, "app", "en",
                                        kBudget));
  Sync({Track("a")});
  const auto held = Item(1);
  held->set_mode(kShowing);
  mirror_->Clear();
  ASSERT_EQ(list_.length(), 1U);
  EXPECT_EQ(Item(0)->label(), "app");
  requests_.clear();
  held->set_mode(kDisabled);
  EXPECT_TRUE(requests_.empty());
  Sync({Track("a", true)});
  EXPECT_EQ(Item(1)->mode(), kShowing);
}

TEST_F(UrlTextTracksTest, ATrackHeldAfterTheMirrorIsGoneAsksForNothing) {
  Sync({Track("a")});
  const auto held = Item(0);
  mirror_.reset();
  held->set_mode(kShowing);
  EXPECT_TRUE(requests_.empty());
}

TEST_F(UrlTextTracksTest, FollowsASelectionThatMovesToAnEarlierTrack) {
  Sync({Track("a"), Track("b", true)});
  std::vector<size_t> showing;
  const Subscription counting = list_.AddChangeListener([this, &showing] {
    showing.push_back(static_cast<size_t>(
        std::ranges::count(Modes(), TextTrackMode::kShowing)));
  });
  Sync({Track("a", true), Track("b")});
  EXPECT_EQ(Modes(), (ModeList{kShowing, kDisabled}));
  EXPECT_EQ(showing, (std::vector<size_t>{0, 1}));
}

TEST_F(UrlTextTracksTest, AChoiceMadeByAListenerWhileFollowingIsKept) {
  Sync({Track("a", true), Track("b"), Track("c")});
  bool chose = false;
  const Subscription choosing = list_.AddChangeListener([this, &chose] {
    if (!std::exchange(chose, true)) {
      Item(2)->set_mode(kShowing);
    }
  });
  Sync({Track("a"), Track("b", true), Track("c")});
  EXPECT_EQ(requests_, std::vector<std::string>{"c"});
  EXPECT_EQ(Modes(), (ModeList{kDisabled, kDisabled, kShowing}));
}

TEST_F(UrlTextTracksTest, AChoiceMadeByAListenerReplacesTheOneInProgress) {
  Sync({Track("a", true), Track("b"), Track("c")});
  bool chose = false;
  const Subscription choosing = list_.AddChangeListener([this, &chose] {
    if (!std::exchange(chose, true)) {
      Item(2)->set_mode(kShowing);
    }
  });
  Item(1)->set_mode(kShowing);
  EXPECT_EQ(requests_, (std::vector<std::string>{"b", "c"}));
  EXPECT_EQ(Modes(), (ModeList{kDisabled, kDisabled, kShowing}));
}

TEST_F(UrlTextTracksTest, AChangeListenerMayClearTheMirrorWhileFollowing) {
  Sync({Track("a", true), Track("b")});
  const Subscription clearing =
      list_.AddChangeListener([this] { mirror_->Clear(); });
  Sync({Track("a"), Track("b", true), Track("c")});
  EXPECT_EQ(list_.length(), 0U);
}

TEST_F(UrlTextTracksTest, ARemoveListenerMayClearTheMirror) {
  Sync({Track("a"), Track("b")});
  const Subscription clearing =
      list_.AddEventListener([this](TextTrackListEventType type) {
        if (type == TextTrackListEventType::kRemoveTrack) {
          mirror_->Clear();
        }
      });
  Sync({Track("b"), Track("c")});
  EXPECT_EQ(list_.length(), 0U);
}

TEST_F(UrlTextTracksTest, AnAddListenerMayClearTheMirror) {
  const Subscription clearing =
      list_.AddEventListener([this](TextTrackListEventType type) {
        if (type == TextTrackListEventType::kAddTrack) {
          mirror_->Clear();
        }
      });
  Sync({Track("a"), Track("b")});
  EXPECT_EQ(list_.length(), 0U);
}

}
}
