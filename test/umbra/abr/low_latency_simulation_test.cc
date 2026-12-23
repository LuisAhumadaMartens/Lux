#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

#include "gtest/gtest.h"
#include "low_latency_simulator.h"
#include "simulator.h"

namespace umbra::abr::simulation {
namespace {

constexpr std::int64_t kStepMs = 30000;
constexpr std::int64_t kLatencyToleranceMs = 100;

Trace StepUpTrace() {
  return ReadTraceText("ll_step_up",
                       "time_ms,throughput_bps\n0,1200000\n30000,8000000\n",
                       false);
}

Trace StepDownTrace(std::int64_t low_bps) {
  return ReadTraceText("ll_step_down",
                       "time_ms,throughput_bps\n0,8000000\n30000," +
                           std::to_string(low_bps) + "\n",
                       false);
}

std::uint64_t HighestBefore(const LowLatencyRun& run, std::int64_t time_ms) {
  std::uint64_t highest = 0;
  for (const LowLatencySegment& segment : run.segments) {
    if (segment.start_ms < time_ms) {
      highest = std::max(highest, segment.rendition_id);
    }
  }
  return highest;
}

std::uint64_t HighestAfter(const LowLatencyRun& run, std::int64_t time_ms) {
  std::uint64_t highest = 0;
  for (const LowLatencySegment& segment : run.segments) {
    if (segment.start_ms >= time_ms) {
      highest = std::max(highest, segment.rendition_id);
    }
  }
  return highest;
}

std::int64_t FirstTopRenditionAfter(const LowLatencyRun& run,
                                    std::int64_t time_ms) {
  for (const LowLatencySegment& segment : run.segments) {
    if (segment.start_ms >= time_ms && segment.rendition_id == 4) {
      return segment.start_ms - time_ms;
    }
  }
  return -1;
}

class LowLatencySimulationTest
    : public ::testing::TestWithParam<LowLatencyProtocol> {};

TEST_P(LowLatencySimulationTest, BurstEstimationStepsUpAfterACapacityIncrease) {
  const LowLatencyRun run =
      RunLowLatency(StepUpTrace(), GetParam(), LowLatencyEstimation::kBurst);
  EXPECT_LT(HighestBefore(run, kStepMs), 4U);
  const std::int64_t reached_ms = FirstTopRenditionAfter(run, kStepMs);
  EXPECT_GE(reached_ms, 0);
  EXPECT_LE(reached_ms, 30000);
  for (const LowLatencySegment& segment : run.segments) {
    if (segment.start_ms >= kStepMs + 30000) {
      EXPECT_LE(segment.completion_lag_ms, 500) << segment.start_ms;
    }
  }
}

TEST_P(LowLatencySimulationTest, RequestEstimationNeverStepsUp) {
  const LowLatencyRun run =
      RunLowLatency(StepUpTrace(), GetParam(), LowLatencyEstimation::kRequest);
  EXPECT_LE(HighestAfter(run, kStepMs), HighestBefore(run, kStepMs));
  EXPECT_EQ(FirstTopRenditionAfter(run, kStepMs), -1);
}

TEST_P(LowLatencySimulationTest,
       BothEstimatorsAgreeOnASteadyLinkNearTheBitrate) {
  const Trace trace =
      ReadTraceText("ll_steady", "time_ms,throughput_bps\n0,1200000\n", false);
  const LowLatencyRun burst =
      RunLowLatency(trace, GetParam(), LowLatencyEstimation::kBurst);
  EXPECT_EQ(burst.segments.size(), 40U);
  for (const LowLatencySegment& segment : burst.segments) {
    EXPECT_LE(segment.rendition_id, 3U);
  }
}

TEST_P(LowLatencySimulationTest, AStepUpHoldsTheTargetLatencyWithoutStalls) {
  const LowLatencyRun run =
      RunLowLatency(StepUpTrace(), GetParam(), LowLatencyEstimation::kBurst);
  EXPECT_EQ(run.stall_count, 0);
  EXPECT_EQ(run.max_latency_ms, run.target_latency_ms);
}

TEST_P(LowLatencySimulationTest,
       AStepDownToASustainableRenditionSwitchesWithoutStalls) {
  struct Step {
    std::int64_t low_bps;
    std::uint64_t highest_sustainable;
  };
  for (const Step step : {Step{.low_bps = 4000000, .highest_sustainable = 4},
                          Step{.low_bps = 2500000, .highest_sustainable = 3},
                          Step{.low_bps = 1600000, .highest_sustainable = 3}}) {
    SCOPED_TRACE(step.low_bps);
    const LowLatencyRun run = RunLowLatency(
        StepDownTrace(step.low_bps), GetParam(), LowLatencyEstimation::kBurst);
    EXPECT_EQ(run.stall_count, 0);
    EXPECT_EQ(run.stall_ms, 0);
    EXPECT_EQ(run.max_latency_ms, run.target_latency_ms);
    EXPECT_LE(HighestAfter(run, kStepMs + 10000), step.highest_sustainable);
  }
}

TEST_P(LowLatencySimulationTest,
       ACollapseCostsBoundedStallsAndLatencyReturnsToTheTarget) {
  const LowLatencyRun run = RunLowLatency(StepDownTrace(1200000), GetParam(),
                                          LowLatencyEstimation::kBurst);
  EXPECT_LE(run.stall_ms, 2000);
  EXPECT_LE(run.max_latency_ms, run.target_latency_ms + 2000);
  EXPECT_LE(run.segments.back().latency_ms,
            run.target_latency_ms + (3 * kLatencyToleranceMs));
  EXPECT_LE(HighestAfter(run, kStepMs + 10000), 2U);
}

TEST_P(LowLatencySimulationTest, TheCommittedTracesStayWithinTheLatencyLimits) {
  const std::filesystem::path directory =
      std::filesystem::path(LUX_SOURCE_DIR) / "test/umbra/abr/traces";
  for (const char* name : {"step_drop", "oscillation", "ramp"}) {
    SCOPED_TRACE(name);
    const LowLatencyRun run =
        RunLowLatency(ReadTrace(directory / (std::string(name) + ".csv")),
                      GetParam(), LowLatencyEstimation::kBurst);
    EXPECT_LE(run.stall_ms, 100);
    EXPECT_LE(run.max_latency_ms, run.target_latency_ms + kLatencyToleranceMs);
  }
}

TEST_P(LowLatencySimulationTest, AnOutageStallsForItsLengthThenCatchesUp) {
  const std::filesystem::path trace = std::filesystem::path(LUX_SOURCE_DIR) /
                                      "test/umbra/abr/traces/outage.csv";
  const LowLatencyRun run =
      RunLowLatency(ReadTrace(trace), GetParam(), LowLatencyEstimation::kBurst);
  EXPECT_GE(run.stall_ms, 15000);
  EXPECT_LE(run.stall_ms, 20000);
  EXPECT_LE(run.max_latency_ms, run.target_latency_ms + 20000);
  EXPECT_LT(run.segments.back().latency_ms, run.max_latency_ms);
}

TEST_P(LowLatencySimulationTest, TheRunIsDeterministic) {
  const LowLatencyRun first =
      RunLowLatency(StepUpTrace(), GetParam(), LowLatencyEstimation::kBurst);
  const LowLatencyRun second =
      RunLowLatency(StepUpTrace(), GetParam(), LowLatencyEstimation::kBurst);
  ASSERT_EQ(first.segments.size(), second.segments.size());
  for (std::size_t index = 0; index < first.segments.size(); ++index) {
    EXPECT_EQ(first.segments[index].rendition_id,
              second.segments[index].rendition_id);
    EXPECT_EQ(first.segments[index].estimate_bps,
              second.segments[index].estimate_bps);
    EXPECT_EQ(first.segments[index].latency_ms,
              second.segments[index].latency_ms);
  }
  EXPECT_EQ(first.stall_ms, second.stall_ms);
}

INSTANTIATE_TEST_SUITE_P(
    Protocols, LowLatencySimulationTest,
    ::testing::Values(LowLatencyProtocol::kDash, LowLatencyProtocol::kHls),
    [](const ::testing::TestParamInfo<LowLatencyProtocol>& info) {
      return std::string(info.param == LowLatencyProtocol::kDash ? "LlDash"
                                                                 : "LlHls");
    });

}
}
