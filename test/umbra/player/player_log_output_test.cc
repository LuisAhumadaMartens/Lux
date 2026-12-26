#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fake_port.h"
#include "gtest/gtest.h"
#include "penumbra/interface/callback_dispatcher.h"
#include "umbra/observability/category.h"
#include "umbra/observability/log.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/settings.h"

namespace umbra::player::test {
namespace {

class PlayerLogOutputTest : public ::testing::Test {
 protected:
  void SetUp() override {
    observability::SetLogLevel(observability::Level::kInfo);
    observability::SetLogCategoryMask(observability::kAllCategories);
  }

  std::unique_ptr<Player> CreatePlayer() {
    auto port = std::make_unique<penumbra::test::FakePort>(nullptr);
    port_ = port.get();
    PlayerOptions options;
    options.post_task = [this](std::function<void()> task,
                               std::chrono::microseconds delay) {
      if (delay == std::chrono::microseconds::zero()) {
        posted_.push_back(std::move(task));
      }
    };
    return internal::PlayerAccess::CreateWithPort(std::move(options),
                                                  std::move(port));
  }

  void RunPosted() {
    while (!posted_.empty()) {
      const std::function<void()> task = std::move(posted_.front());
      posted_.erase(posted_.begin());
      task();
    }
  }

  [[nodiscard]] std::size_t Count(std::string_view line) const {
    return static_cast<std::size_t>(std::ranges::count(
        port_->Logs(), line, &penumbra::test::FakeLogEntry::message));
  }

  std::vector<std::function<void()>> posted_;
  penumbra::test::FakePort* port_ = nullptr;
};

TEST_F(PlayerLogOutputTest, EngineWarningsReachThePlayersPort) {
  const std::unique_ptr<Player> player = CreatePlayer();
  ASSERT_NE(player, nullptr);
  LUX_LOG(kText, kWarning) << "cue dropped";
  EXPECT_EQ(Count("[text] cue dropped"), 1U);
}

TEST_F(PlayerLogOutputTest, TheLogSettingsGateEngineRecords) {
  const std::unique_ptr<Player> player = CreatePlayer();
  ASSERT_NE(player, nullptr);
  ASSERT_FALSE(
      player->settings().Set("observability.log.level", "error").has_value());
  RunPosted();
  LUX_LOG(kText, kWarning) << "quiet";
  LUX_LOG(kText, kError) << "loud";
  EXPECT_EQ(Count("[text] quiet"), 0U);
  EXPECT_EQ(Count("[text] loud"), 1U);
  ASSERT_FALSE(
      player->settings()
          .Set("observability.log.categories", std::vector<std::string>{"net"})
          .has_value());
  RunPosted();
  LUX_LOG(kText, kError) << "other category";
  LUX_LOG(kNet, kError) << "admitted category";
  EXPECT_EQ(Count("[text] other category"), 0U);
  EXPECT_EQ(Count("[net] admitted category"), 1U);
}

TEST_F(PlayerLogOutputTest, OnePlayersSettingsDoNotSilenceAnother) {
  const std::unique_ptr<Player> verbose = CreatePlayer();
  ASSERT_NE(verbose, nullptr);
  const penumbra::test::FakePort* first = port_;
  std::unique_ptr<Player> quiet = CreatePlayer();
  ASSERT_NE(quiet, nullptr);
  ASSERT_FALSE(
      quiet->settings().Set("observability.log.level", "error").has_value());
  RunPosted();
  LUX_LOG(kText, kWarning) << "for the other player";
  EXPECT_EQ(Count("[text] for the other player"), 0U);
  EXPECT_EQ(std::ranges::count(first->Logs(),
                               std::string_view("[text] for the other player"),
                               &penumbra::test::FakeLogEntry::message),
            1);
  quiet.reset();
  EXPECT_EQ(observability::GetLogLevel(), observability::Level::kInfo);
}

TEST_F(PlayerLogOutputTest, AWarningRaisedInAPortCallbackIsPosted) {
  const std::unique_ptr<Player> player = CreatePlayer();
  ASSERT_NE(player, nullptr);
  RunPosted();
  {
    const penumbra::CallbackScope callback;
    LUX_LOG(kDemux, kWarning) << "during a callback";
    EXPECT_EQ(Count("[demux] during a callback"), 0U);
  }
  RunPosted();
  EXPECT_EQ(Count("[demux] during a callback"), 1U);
}

TEST_F(PlayerLogOutputTest, ADestroyedPlayerLeavesNoOutputBehind) {
  std::unique_ptr<Player> player = CreatePlayer();
  ASSERT_NE(player, nullptr);
  {
    const penumbra::CallbackScope callback;
    LUX_LOG(kDemux, kWarning) << "posted before destruction";
  }
  port_ = nullptr;
  player.reset();
  RunPosted();
  LUX_LOG(kText, kWarning) << "after destruction";
}

}
}
