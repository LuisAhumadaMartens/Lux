#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "absl/time/time.h"
#include "fake_port.h"
#include "gtest/gtest.h"
#include "ladder_fixture.h"
#include "ladder_player_fixture.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "umbra/player/play_result.h"

namespace umbra::player::test {
namespace {

constexpr int kSettleSteps = 8;

class BufferGoalPlayerTest : public LadderPlayerTest {
 protected:
  void SetUp() override {
    LadderPlayerTest::SetUp();
    transport_ =
        std::make_shared<pipeline::test::LadderTransport>(SegmentBody(), 4);
  }

  void Play() {
    Start();
    Do([this] { player_->Play([](const PlayResult&) {}); });
    PortState(penumbra::PlayerState::kPresenting);
  }

  void Set(const std::string& key, std::int64_t value) {
    Do([this, &key, value] {
      ASSERT_FALSE(player_->settings().Set(key, value).has_value());
    });
  }

  [[nodiscard]] std::size_t SegmentRequests() const {
    return transport_->Urls().size();
  }
};

class LowMemoryBufferGoalPlayerTest : public BufferGoalPlayerTest {
 protected:
  void SetUp() override {
    port_.SetDeviceMemorySignals({.low_ram_device = true,
                                  .total_memory_bytes = std::nullopt,
                                  .device_memory_gib = std::nullopt});
    BufferGoalPlayerTest::SetUp();
  }
};

TEST_F(BufferGoalPlayerTest, FetchStopsAtThePlayheadPlusTheForwardGoal) {
  Set("buffer.forward_goal_ms", 5000);
  Play();
  Steps(kSettleSteps);
  EXPECT_EQ(SegmentRequests(), 2U);

  Do([this] { Fake()->SetMediaTime(penumbra::MediaTime::FromSeconds(8)); });
  Steps(kSettleSteps);
  EXPECT_EQ(SegmentRequests(), 4U);
}

TEST_F(BufferGoalPlayerTest, ARaisedGoalAppliesToTheCurrentLoad) {
  Set("buffer.forward_goal_ms", 5000);
  Play();
  Steps(kSettleSteps);
  ASSERT_EQ(SegmentRequests(), 2U);

  Set("buffer.forward_goal_ms", 13'000);
  Steps(kSettleSteps);
  EXPECT_EQ(SegmentRequests(), 4U);
}

TEST_F(BufferGoalPlayerTest, ALoweredGoalAppliesToTheCurrentLoad) {
  Set("buffer.forward_goal_ms", 9000);
  Play();
  Steps(kSettleSteps);
  ASSERT_EQ(SegmentRequests(), 3U);

  Set("buffer.forward_goal_ms", 4000);
  Do([this] { Fake()->SetMediaTime(penumbra::MediaTime::FromSeconds(6)); });
  Steps(kSettleSteps);
  EXPECT_EQ(SegmentRequests(), 3U);

  Do([this] { Fake()->SetMediaTime(penumbra::MediaTime::FromSeconds(9)); });
  Steps(kSettleSteps);
  EXPECT_EQ(SegmentRequests(), 4U);
}

TEST_F(BufferGoalPlayerTest, CriticalMemoryPressureHalvesTheFetchWindow) {
  Set("buffer.forward_goal_ms", 16'000);
  Do([this] {
    ASSERT_TRUE(
        port_.SignalMemoryPressure(penumbra::MemoryPressure::kCritical).ok());
  });
  env_.FastForwardBy(absl::Milliseconds(1));
  Play();
  Steps(kSettleSteps);
  EXPECT_EQ(SegmentRequests(), 2U);
}

TEST_F(LowMemoryBufferGoalPlayerTest, TheProfileLimitBoundsTheFetchWindow) {
  Set("buffer.forward_goal_ms", 600'000);
  Play();
  Steps(kSettleSteps);
  EXPECT_EQ(SegmentRequests(), 3U);
}

}
}
