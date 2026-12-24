#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "c_api_test_support.h"
#include "fake_port.h"
#include "gtest/gtest.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"
#include "umbra/c_api/testing.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"

namespace {

class CApiVideoOutputTest : public ::testing::Test {
 protected:
  void SetUp() override {
    umbra::c_api::testing::SetPlayerCreator(
        [this](umbra::player::PlayerOptions options) {
          auto control = std::make_shared<lux::test::OptionsRunner>(options);
          port_ = std::make_shared<penumbra::test::FakePort>(control);
          if (records_) {
            port_->RecordVideoOutputs(outputs_);
          }
          umbra::player::internal::PlayerDependencies dependencies;
          dependencies.port = port_;
          dependencies.factory = lux::test::BorrowFactory(*port_);
          dependencies.capabilities = lux::test::BorrowCapabilities(*port_);
          return umbra::player::internal::PlayerAccess::Create(
              std::move(options), control, std::move(dependencies));
        });
  }

  void TearDown() override {
    if (handle_ != 0) {
      EXPECT_EQ(lux_player_destroy(handle_), LUX_STATUS_OK);
    }
    umbra::c_api::testing::SetPlayerCreator({});
  }

  void Create() {
    lux_player_config config{};
    config.struct_size = sizeof(config);
    ASSERT_EQ(lux_player_create(&config, &handle_), LUX_STATUS_OK);
  }

  bool records_ = true;
  std::shared_ptr<penumbra::test::FakePort> port_;
  std::shared_ptr<std::vector<void*>> outputs_ =
      std::make_shared<std::vector<void*>>();
  lux_handle handle_ = 0;
  int window_ = 0;
};

TEST_F(CApiVideoOutputTest, AttachesAndDetachesTheWindow) {
  Create();

  EXPECT_EQ(lux_player_set_video_output(handle_, &window_), LUX_STATUS_OK);
  EXPECT_EQ(lux_player_set_video_output(handle_, nullptr), LUX_STATUS_OK);

  EXPECT_EQ(*outputs_, (std::vector<void*>{&window_, nullptr}));
}

TEST_F(CApiVideoOutputTest, DestroyDetachesBeforeItReturns) {
  Create();
  ASSERT_EQ(lux_player_set_video_output(handle_, &window_), LUX_STATUS_OK);
  const std::shared_ptr<penumbra::test::FakePort> retained_port = port_;

  ASSERT_EQ(lux_player_destroy(handle_), LUX_STATUS_OK);
  const lux_handle destroyed = std::exchange(handle_, 0);

  EXPECT_EQ(*outputs_, (std::vector<void*>{&window_, nullptr}));
  EXPECT_EQ(lux_player_set_video_output(destroyed, &window_),
            LUX_STATUS_INVALID_HANDLE);
}

TEST_F(CApiVideoOutputTest, APortWithoutVideoOutputsIsUnsupported) {
  records_ = false;
  Create();

  EXPECT_EQ(lux_player_set_video_output(handle_, &window_),
            LUX_STATUS_UNSUPPORTED);
}

TEST_F(CApiVideoOutputTest, ARefusedWindowIsAnInvalidArgument) {
  Create();
  port_->SetVideoOutputStatus(absl::InvalidArgumentError("abandoned window"));

  EXPECT_EQ(lux_player_set_video_output(handle_, &window_),
            LUX_STATUS_INVALID_ARGUMENT);
}

TEST_F(CApiVideoOutputTest, OnlyTheOwningThreadChangesTheOutput) {
  Create();
  lux_status status = LUX_STATUS_OK;

  std::thread other([this, &status] {
    status = lux_player_set_video_output(handle_, &window_);
  });
  other.join();

  EXPECT_EQ(status, LUX_STATUS_WRONG_THREAD);
  EXPECT_TRUE(outputs_->empty());
}

}
