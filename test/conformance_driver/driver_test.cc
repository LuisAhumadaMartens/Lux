#include "lux_conformance/driver.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "absl/strings/numbers.h"
#include "event_trace.h"
#include "gtest/gtest.h"
#include "umbra/c_api/abi.h"
#include "umbra/c_api/c_api.h"

namespace lux::conformance {
namespace {

using Names = std::vector<std::string>;
using umbra::player::conformance::CompareEventSequences;
using umbra::player::conformance::EventTrace;
using umbra::player::conformance::ParseEventTrace;
using umbra::player::conformance::TraceStep;

constexpr std::string_view kSource = "https://example.test/media.mp4";

constexpr std::array<std::string_view, 24> kElementEvents = {
    "loadstart",      "progress",   "suspend",        "abort",
    "error",          "emptied",    "stalled",        "loadedmetadata",
    "loadeddata",     "canplay",    "canplaythrough", "playing",
    "waiting",        "seeking",    "seeked",         "ended",
    "durationchange", "timeupdate", "play",           "pause",
    "ratechange",     "resize",     "volumechange",   "warning"};

constexpr std::array<std::string_view, 6> kDriverActions = {
    "open", "fail_open", "preroll", "presenting", "complete_seek", "advance"};

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream stream(path);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}

std::vector<std::filesystem::path> TraceFiles() {
  std::vector<std::filesystem::path> files;
  for (const auto& entry :
       std::filesystem::directory_iterator(LUX_TRACE_DIRECTORY)) {
    if (entry.path().extension() == ".trace") {
      files.push_back(entry.path());
    }
  }
  std::ranges::sort(files);
  return files;
}

std::string ParameterName(
    const ::testing::TestParamInfo<std::filesystem::path>& info) {
  std::string name = info.param.stem().string();
  std::ranges::replace(name, '-', '_');
  return name;
}

int32_t DriverStep(lux_conformance_driver driver, std::string_view action,
                   double argument = 0.0) {
  return lux_conformance_driver_step(driver, action.data(), action.size(),
                                     argument);
}

class ConformanceDriverTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_EQ(lux_conformance_driver_create(&driver_), LUX_STATUS_OK);
    lux_player_config config{};
    config.struct_size = sizeof(config);
    ASSERT_EQ(lux_player_create(&config, &player_), LUX_STATUS_OK);
    ASSERT_EQ(lux_conformance_driver_attach(driver_, player_), LUX_STATUS_OK);
  }

  void TearDown() override {
    if (player_ != 0) {
      EXPECT_EQ(lux_player_destroy(player_), LUX_STATUS_OK);
    }
    if (driver_ != 0) {
      EXPECT_EQ(lux_conformance_driver_destroy(driver_), LUX_STATUS_OK);
    }
  }

  [[nodiscard]] Names Pull() const {
    Names names;
    for (;;) {
      lux_queue_entry entry{};
      entry.struct_size = sizeof(entry);
      uint8_t available = 0;
      EXPECT_EQ(lux_player_poll_entry(player_, &entry, &available),
                LUX_STATUS_OK);
      if (available == 0) {
        return names;
      }
      if (entry.kind == LUX_QUEUE_PLAY_RESULT) {
        names.emplace_back(
            entry.play_result == LUX_PLAY_OK ? "result:ok" : "result:rejected");
      } else if (entry.event.type < kElementEvents.size()) {
        names.emplace_back(kElementEvents.at(entry.event.type));
      }
    }
  }

  static uint8_t Flag(double number) { return number != 0.0 ? 1 : 0; }

  [[nodiscard]] std::optional<int32_t> DriveEnvironment(std::string_view action,
                                                        double number) const {
    if (action == "set_src") {
      const int32_t status = DriverStep(driver_, action, number);
      return status != LUX_STATUS_OK
                 ? status
                 : lux_player_set_source(player_, kSource.data(),
                                         kSource.size());
    }
    if (action == "seek") {
      const int32_t status = DriverStep(driver_, action);
      return status != LUX_STATUS_OK
                 ? status
                 : lux_player_set_current_time(player_, number);
    }
    if (action == "finish_playback") {
      const int32_t status = lux_player_set_preload(player_, LUX_PRELOAD_AUTO);
      return status != LUX_STATUS_OK ? status : DriverStep(driver_, action);
    }
    if (std::ranges::find(kDriverActions, action) != kDriverActions.end()) {
      return DriverStep(driver_, action, number);
    }
    return std::nullopt;
  }

  std::optional<int32_t> DriveElement(std::string_view action, double number) {
    if (action == "set_src_empty") {
      return lux_player_set_source(player_, "", 0);
    }
    if (action == "play") {
      return lux_player_play_with_id(player_, ++play_requests_);
    }
    if (action == "pause") {
      return lux_player_pause(player_);
    }
    if (action == "load") {
      return lux_player_load(player_);
    }
    if (action == "set_rate") {
      return lux_player_set_playback_rate(player_, number);
    }
    if (action == "set_volume") {
      return lux_player_set_volume(player_, number);
    }
    if (action == "set_muted") {
      return lux_player_set_muted(player_, Flag(number));
    }
    if (action == "set_loop") {
      return lux_player_set_loop(player_, Flag(number));
    }
    if (action == "set_autoplay") {
      return lux_player_set_autoplay(player_, Flag(number));
    }
    if (action == "observe") {
      return LUX_STATUS_OK;
    }
    return std::nullopt;
  }

  bool RunStep(const TraceStep& step, std::string& error) {
    const std::string& action = step.action;
    double number = 0.0;
    if (!step.arguments.empty() &&
        !absl::SimpleAtod(step.arguments.front(), &number)) {
      error = "step " + action + ": numeric argument expected";
      return false;
    }
    std::optional<int32_t> status = DriveEnvironment(action, number);
    if (!status.has_value()) {
      status = DriveElement(action, number);
    }
    if (!status.has_value()) {
      error = "unknown trace action: " + action;
      return false;
    }
    if (*status != LUX_STATUS_OK) {
      error = "step " + action + " returned " + std::to_string(*status);
      return false;
    }
    return true;
  }

  lux_conformance_driver driver_ = 0;
  lux_handle player_ = 0;
  uint64_t play_requests_ = 0;
};

class CAbiTraceReplayTest
    : public ConformanceDriverTest,
      public ::testing::WithParamInterface<std::filesystem::path> {};

TEST_P(CAbiTraceReplayTest, ReplaysWithoutDifference) {
  EventTrace trace;
  std::string error;
  ASSERT_TRUE(ParseEventTrace(ReadFile(GetParam()), trace, error)) << error;
  static_cast<void>(Pull());
  size_t index = 0;
  for (const TraceStep& step : trace.steps) {
    ++index;
    ASSERT_TRUE(RunStep(step, error)) << error;
    Names actual = Pull();
    for (const std::string& ignored : trace.ignored) {
      std::erase(actual, ignored);
    }
    const std::string difference = CompareEventSequences(step.expected, actual);
    EXPECT_EQ(difference, "")
        << trace.name << " step " << index << " (" << step.action << ")";
  }
}

INSTANTIATE_TEST_SUITE_P(RecordedTraces, CAbiTraceReplayTest,
                         ::testing::ValuesIn(TraceFiles()), ParameterName);

TEST_F(ConformanceDriverTest, FiresTimersInOrderOfFakeTime) {
  ASSERT_EQ(DriverStep(driver_, "set_src", 3000), LUX_STATUS_OK);
  ASSERT_EQ(lux_player_set_source(player_, kSource.data(), kSource.size()),
            LUX_STATUS_OK);
  EXPECT_EQ(Pull(), Names{"loadstart"});
  ASSERT_EQ(DriverStep(driver_, "advance", 2999), LUX_STATUS_OK);
  EXPECT_EQ(Pull(), Names{});
  ASSERT_EQ(DriverStep(driver_, "advance", 1), LUX_STATUS_OK);
  EXPECT_EQ(Pull(), Names{"stalled"});
}

TEST_F(ConformanceDriverTest, ReopensTheSameSourceOnLoad) {
  ASSERT_EQ(DriverStep(driver_, "set_src", 3000), LUX_STATUS_OK);
  ASSERT_EQ(lux_player_set_source(player_, kSource.data(), kSource.size()),
            LUX_STATUS_OK);
  ASSERT_EQ(DriverStep(driver_, "open"), LUX_STATUS_OK);
  ASSERT_EQ(lux_player_load(player_), LUX_STATUS_OK);
  ASSERT_EQ(DriverStep(driver_, "open"), LUX_STATUS_OK);
  const Names events = Pull();
  EXPECT_NE(std::ranges::find(events, "loadedmetadata"), events.end());
}

TEST_F(ConformanceDriverTest, AnEmptySourceNeedsNoPointer) {
  EXPECT_EQ(lux_player_set_source(player_, nullptr, 1),
            LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(Pull(), Names{});
  ASSERT_EQ(lux_player_set_source(player_, nullptr, 0), LUX_STATUS_OK);
  EXPECT_EQ(Pull(), (Names{"loadstart", "error"}));
  std::array<char, 8> source{};
  size_t size = source.size();
  EXPECT_EQ(lux_player_get_source(player_, source.data(), &size),
            LUX_STATUS_OK);
  EXPECT_EQ(size, 0U);
}

TEST_F(ConformanceDriverTest, RejectsUnknownActionsAndBadArguments) {
  EXPECT_EQ(DriverStep(driver_, "play"), LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(DriverStep(driver_, "advance", -1), LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(DriverStep(driver_, "set_src", 1e12), LUX_STATUS_INVALID_ARGUMENT);
  EXPECT_EQ(lux_conformance_driver_step(driver_, nullptr, 0, 0),
            LUX_STATUS_INVALID_ARGUMENT);
}

TEST_F(ConformanceDriverTest, ReportsStepsThatHaveNothingToActOn) {
  EXPECT_EQ(DriverStep(driver_, "open"), LUX_STATUS_UNSUPPORTED);
  EXPECT_EQ(DriverStep(driver_, "preroll"), LUX_STATUS_UNSUPPORTED);
  EXPECT_EQ(DriverStep(driver_, "presenting"), LUX_STATUS_UNSUPPORTED);
  ASSERT_EQ(DriverStep(driver_, "set_src", 1000), LUX_STATUS_OK);
  EXPECT_EQ(DriverStep(driver_, "open"), LUX_STATUS_UNSUPPORTED);
  EXPECT_EQ(DriverStep(driver_, "fail_open"), LUX_STATUS_UNSUPPORTED);
  EXPECT_EQ(DriverStep(driver_, "decode_error"), LUX_STATUS_UNSUPPORTED);
}

TEST_F(ConformanceDriverTest, AttachesOnlyOnceAndOnlyToItsOwnPlayer) {
  EXPECT_EQ(lux_conformance_driver_attach(driver_, player_),
            LUX_STATUS_UNSUPPORTED);
  lux_player_config config{};
  config.struct_size = sizeof(config);
  lux_conformance_driver second = 0;
  ASSERT_EQ(lux_conformance_driver_create(&second), LUX_STATUS_OK);
  EXPECT_EQ(lux_conformance_driver_attach(second, player_),
            LUX_STATUS_UNSUPPORTED);
  lux_handle other = 0;
  ASSERT_EQ(lux_player_create(&config, &other), LUX_STATUS_OK);
  EXPECT_EQ(lux_conformance_driver_attach(second, player_),
            LUX_STATUS_UNSUPPORTED);
  EXPECT_EQ(lux_conformance_driver_attach(second, 0),
            LUX_STATUS_INVALID_HANDLE);
  EXPECT_EQ(lux_conformance_driver_attach(second, other), LUX_STATUS_OK);
  EXPECT_EQ(lux_player_destroy(other), LUX_STATUS_OK);
  EXPECT_EQ(DriverStep(second, "presenting"), LUX_STATUS_INVALID_HANDLE);
  EXPECT_EQ(lux_conformance_driver_destroy(second), LUX_STATUS_OK);
}

TEST_F(ConformanceDriverTest, HoldsOnePendingDriverAtATime) {
  lux_conformance_driver pending = 0;
  ASSERT_EQ(lux_conformance_driver_create(&pending), LUX_STATUS_OK);
  lux_conformance_driver refused = 7;
  EXPECT_EQ(lux_conformance_driver_create(&refused), LUX_STATUS_UNSUPPORTED);
  EXPECT_EQ(refused, 0U);
  EXPECT_EQ(DriverStep(pending, "advance", 1), LUX_STATUS_UNSUPPORTED);
  EXPECT_EQ(lux_conformance_driver_destroy(pending), LUX_STATUS_OK);
  EXPECT_EQ(lux_conformance_driver_destroy(pending), LUX_STATUS_INVALID_HANDLE);
  lux_conformance_driver next = 0;
  ASSERT_EQ(lux_conformance_driver_create(&next), LUX_STATUS_OK);
  EXPECT_EQ(lux_conformance_driver_destroy(next), LUX_STATUS_OK);
  EXPECT_EQ(lux_conformance_driver_create(nullptr),
            LUX_STATUS_INVALID_ARGUMENT);
}

TEST_F(ConformanceDriverTest, RefusesCallsFromAnotherThread) {
  int32_t step = LUX_STATUS_OK;
  int32_t attach = LUX_STATUS_OK;
  int32_t destroy = LUX_STATUS_OK;
  std::thread other([&] {
    step = DriverStep(driver_, "advance", 1);
    attach = lux_conformance_driver_attach(driver_, player_);
    destroy = lux_conformance_driver_destroy(driver_);
  });
  other.join();
  EXPECT_EQ(step, LUX_STATUS_WRONG_THREAD);
  EXPECT_EQ(attach, LUX_STATUS_WRONG_THREAD);
  EXPECT_EQ(destroy, LUX_STATUS_WRONG_THREAD);
}

TEST_F(ConformanceDriverTest, PreservesPendingDriverAcrossOtherThreadCreates) {
  lux_conformance_driver pending = 0;
  ASSERT_EQ(lux_conformance_driver_create(&pending), LUX_STATUS_OK);
  std::thread other([] {
    lux_player_config config{};
    config.struct_size = sizeof(config);
    config.headless = 1;
    lux_handle player = 0;
    ASSERT_EQ(lux_player_create(&config, &player), LUX_STATUS_OK);
    EXPECT_EQ(lux_player_destroy(player), LUX_STATUS_OK);
  });
  other.join();
  lux_player_config config{};
  config.struct_size = sizeof(config);
  lux_handle player = 0;
  ASSERT_EQ(lux_player_create(&config, &player), LUX_STATUS_OK);
  EXPECT_EQ(lux_conformance_driver_attach(pending, player), LUX_STATUS_OK);
  EXPECT_EQ(lux_player_destroy(player), LUX_STATUS_OK);
  EXPECT_EQ(lux_conformance_driver_destroy(pending), LUX_STATUS_OK);
}

}
}
