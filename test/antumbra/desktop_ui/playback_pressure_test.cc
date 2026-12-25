#include "lux/desktop_ui/playback_pressure.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#include "absl/time/time.h"
#include "driver_harness.h"
#include "penumbra/desktop/video/ambient_fill.h"
#include "umbra/player/port_access.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using penumbra::desktop::AmbientConditions;
using umbra::player::internal::PlaybackPressure;

umbra::ui::UiConfig Animated() {
  umbra::ui::UiConfig config;
  config.animated_slots = umbra::ui::kAllAnimationSlots;
  return config;
}

struct Machine {
  AmbientConditions conditions;
  int reads = 0;

  PlaybackPressureReporter::ConditionsReader Reader() {
    return [this] {
      ++reads;
      return conditions;
    };
  }
};

class PlaybackPressureTest : public ::testing::Test {
 protected:
  void SetUp() override {
    harness_.Prepare(false);
    Report();
  }

  void Report() { reporter_.Report(harness_.Driver(), playback_); }

  void ReportAfterRefresh() {
    harness_.Advance(absl::Microseconds(kMachineConditionsRefreshUs));
    Report();
  }

  [[nodiscard]] bool GivesWay() {
    return harness_.Driver().TakeSnapshot()->animations.give_way;
  }

  [[nodiscard]] bool NextTransitionEndsAtOnce() {
    harness_.Send(umbra::ui::ToggleMute{});
    const auto starts = harness_.Driver().TakeSnapshot()->animations.starts;
    return !starts.empty() && starts.back().at_end;
  }

  Machine machine_;
  PlaybackPressure playback_;
  testing::DriverHarness harness_{Animated()};
  PlaybackPressureReporter reporter_{machine_.Reader()};
};

struct Signal {
  std::string_view name;
  void (*set)(AmbientConditions&, PlaybackPressure&, bool);
};

class PlaybackPressureSignalTest
    : public PlaybackPressureTest,
      public ::testing::WithParamInterface<Signal> {};

TEST_P(PlaybackPressureSignalTest, EndsTransitionsUntilItClears) {
  EXPECT_FALSE(GivesWay());
  EXPECT_FALSE(NextTransitionEndsAtOnce());

  GetParam().set(machine_.conditions, playback_, true);
  ReportAfterRefresh();
  EXPECT_TRUE(GivesWay());
  EXPECT_TRUE(NextTransitionEndsAtOnce());

  GetParam().set(machine_.conditions, playback_, false);
  ReportAfterRefresh();
  EXPECT_FALSE(GivesWay());
  EXPECT_FALSE(NextTransitionEndsAtOnce());
}

TEST_P(PlaybackPressureSignalTest, ShowsTheStillLoadingIcon) {
  harness_.Send(umbra::ui::LoadStarted{});
  harness_.AdvanceMillis(500);
  auto loops = harness_.Driver().TakeSnapshot()->animations.loops;
  ASSERT_EQ(loops.size(), 1U);
  EXPECT_FALSE(loops[0].static_icon);

  GetParam().set(machine_.conditions, playback_, true);
  ReportAfterRefresh();
  loops = harness_.Driver().TakeSnapshot()->animations.loops;
  ASSERT_EQ(loops.size(), 1U);
  EXPECT_TRUE(loops[0].static_icon);
}

INSTANTIATE_TEST_SUITE_P(
    Signals, PlaybackPressureSignalTest,
    ::testing::Values(
        Signal{.name = "ConstrainedPlayerMemory",
               .set = [](AmbientConditions&, PlaybackPressure& playback,
                         bool on) { playback.memory_constrained = on; }},
        Signal{.name = "LowMachineMemory",
               .set = [](AmbientConditions& machine, PlaybackPressure&,
                         bool on) { machine.low_memory = on; }},
        Signal{.name = "PowerSaving",
               .set = [](AmbientConditions& machine, PlaybackPressure&,
                         bool on) { machine.power_saving = on; }},
        Signal{.name = "ThermalPressure",
               .set = [](AmbientConditions& machine, PlaybackPressure&,
                         bool on) { machine.thermal_pressure = on; }}),
    [](const auto& info) { return std::string(info.param.name); });

TEST_F(PlaybackPressureTest, ALateFrameGivesWayForTheHold) {
  harness_.Send(umbra::ui::LoadStarted{});
  harness_.AdvanceMillis(500);
  playback_.late_video_reports = 1;
  Report();
  EXPECT_TRUE(GivesWay());
  EXPECT_TRUE(
      harness_.Driver().TakeSnapshot()->animations.loops[0].static_icon);

  harness_.Advance(absl::Microseconds(umbra::ui::kLateFrameHoldUs - 1));
  Report();
  EXPECT_TRUE(GivesWay());
  harness_.Advance(absl::Microseconds(1));
  Report();
  EXPECT_FALSE(GivesWay());
}

TEST_F(PlaybackPressureTest, EveryNewLateFrameRestartsTheHold) {
  playback_.late_video_reports = 1;
  Report();
  harness_.Advance(absl::Microseconds(umbra::ui::kLateFrameHoldUs - 1));
  playback_.late_video_reports = 2;
  Report();
  harness_.Advance(absl::Microseconds(umbra::ui::kLateFrameHoldUs - 1));
  EXPECT_TRUE(GivesWay());
  harness_.Advance(absl::Microseconds(1));
  EXPECT_FALSE(GivesWay());
}

TEST_F(PlaybackPressureTest, FramesLateBeforeTheFirstReportAreIgnored) {
  PlaybackPressureReporter reporter(machine_.Reader());
  reporter.Report(harness_.Driver(),
                  {.memory_constrained = false, .late_video_reports = 7});
  EXPECT_FALSE(GivesWay());
}

TEST_F(PlaybackPressureTest, TheMachineIsReadAtMostOncePerInterval) {
  const int reads = machine_.reads;
  harness_.Advance(absl::Microseconds(kMachineConditionsRefreshUs - 1));
  Report();
  EXPECT_EQ(machine_.reads, reads);
  harness_.Advance(absl::Microseconds(1));
  Report();
  EXPECT_EQ(machine_.reads, reads + 1);
}

TEST_F(PlaybackPressureTest, ReportingKeepsTheVisibilityTheDriverHolds) {
  harness_.Send(umbra::ui::AnimationEnvironmentChanged{.low_memory = false,
                                                       .power_saving = false,
                                                       .thermal = false,
                                                       .visible = false});
  machine_.conditions.power_saving = true;
  ReportAfterRefresh();
  EXPECT_FALSE(harness_.Driver().State().environment.visible);
  EXPECT_TRUE(harness_.Driver().State().environment.power_saving);
}

class PlatformProfileTest : public ::testing::Test {
 protected:
  void TearDown() override { std::filesystem::remove(path_); }

  void Write(std::string_view contents) { std::ofstream(path_) << contents; }

  const std::filesystem::path path_ =
      std::filesystem::temp_directory_path() /
      ("lux_platform_profile_" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
};

TEST_F(PlatformProfileTest, OnlyTheLowPowerProfileSavesPower) {
  using penumbra::desktop::PlatformProfileSavesPower;
  EXPECT_FALSE(PlatformProfileSavesPower(path_));
  Write("low-power\n");
  EXPECT_TRUE(PlatformProfileSavesPower(path_));
  Write("balanced\n");
  EXPECT_FALSE(PlatformProfileSavesPower(path_));
  Write("");
  EXPECT_FALSE(PlatformProfileSavesPower(path_));
}

}
}
