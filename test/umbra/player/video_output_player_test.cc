#include <memory>
#include <vector>

#include "absl/status/status.h"
#include "gtest/gtest.h"
#include "player_fixture.h"
#include "umbra/player/player.h"

namespace umbra::player::test {
namespace {

class VideoOutputPlayerTest : public PlayerFixture {
 protected:
  void RecordOutputs() { port_.RecordVideoOutputs(outputs_); }

  VideoOutputResult Attach(void* window) {
    VideoOutputResult result = VideoOutputResult::kRejected;
    Do([this, window, &result] { result = player_->SetVideoOutput(window); });
    return result;
  }

  std::shared_ptr<std::vector<void*>> outputs_ =
      std::make_shared<std::vector<void*>>();
  int first_window_ = 0;
  int second_window_ = 0;
};

TEST_F(VideoOutputPlayerTest, APortWithoutVideoOutputsReportsUnsupported) {
  Create();

  EXPECT_EQ(Attach(&first_window_), VideoOutputResult::kUnsupported);
  EXPECT_EQ(Attach(nullptr), VideoOutputResult::kUnsupported);
}

TEST_F(VideoOutputPlayerTest, PassesEachChangeToThePortInOrder) {
  RecordOutputs();
  Create();

  EXPECT_EQ(Attach(&first_window_), VideoOutputResult::kAccepted);
  EXPECT_EQ(Attach(&second_window_), VideoOutputResult::kAccepted);
  EXPECT_EQ(Attach(nullptr), VideoOutputResult::kAccepted);

  EXPECT_EQ(*outputs_,
            (std::vector<void*>{&first_window_, &second_window_, nullptr}));
}

TEST_F(VideoOutputPlayerTest, TheOutputOutlivesLoadsAndSourceChanges) {
  RecordOutputs();
  Create();
  ASSERT_EQ(Attach(&first_window_), VideoOutputResult::kAccepted);

  SetSrc("fake://first");
  Open();
  SetSrc("fake://second");
  Open();
  Do([this] { player_->Load(); });

  EXPECT_EQ(*outputs_, std::vector<void*>{&first_window_});
}

TEST_F(VideoOutputPlayerTest, DestructionDetachesAnAttachedOutput) {
  RecordOutputs();
  Create();
  ASSERT_EQ(Attach(&first_window_), VideoOutputResult::kAccepted);

  Destroy();

  EXPECT_EQ(*outputs_, (std::vector<void*>{&first_window_, nullptr}));
}

TEST_F(VideoOutputPlayerTest, DestructionDoesNotDetachTwice) {
  RecordOutputs();
  Create();
  ASSERT_EQ(Attach(&first_window_), VideoOutputResult::kAccepted);
  ASSERT_EQ(Attach(nullptr), VideoOutputResult::kAccepted);

  Destroy();

  EXPECT_EQ(*outputs_, (std::vector<void*>{&first_window_, nullptr}));
}

TEST_F(VideoOutputPlayerTest, ARefusedOutputIsNotHeld) {
  RecordOutputs();
  Create();
  ASSERT_EQ(Attach(&first_window_), VideoOutputResult::kAccepted);
  port_.SetVideoOutputStatus(absl::InvalidArgumentError("abandoned window"));

  EXPECT_EQ(Attach(&second_window_), VideoOutputResult::kRejected);
  Destroy();

  EXPECT_EQ(*outputs_, (std::vector<void*>{&first_window_, &second_window_}));
}

}
}
