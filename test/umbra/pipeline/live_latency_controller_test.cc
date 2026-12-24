#include "umbra/pipeline/live_latency_controller.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <optional>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/platform.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::pipeline {
namespace {

constexpr std::int64_t kBufferAhead = 2000;

LiveLatencyConfig BaseConfig() {
  LiveLatencyConfig config;
  config.target_latency_ms = 4000;
  config.min_latency_ms = 2000;
  config.max_latency_ms = 12000;
  return config;
}

LiveLatencySample Sample(std::int64_t now_ms, std::int64_t latency_ms,
                         std::int64_t buffer_ms = kBufferAhead) {
  return LiveLatencySample{
      .now_ms = now_ms, .latency_ms = latency_ms, .buffer_ms = buffer_ms};
}

settings::Snapshot SnapshotWith(
    const std::function<void(settings::Store&)>& configure) {
  settings::Store store(settings::GetRegistry(), settings::Platform::kLinux);
  configure(store);
  return store.TakeSnapshot();
}

TEST(LiveLatencyControllerTest, HoldsNormalSpeedAtTheTarget) {
  LiveLatencyController controller(BaseConfig());
  const LiveLatencyDecision decision = controller.Update(Sample(0, 4000));
  EXPECT_EQ(decision.action, LiveLatencyAction::kHold);
  EXPECT_EQ(decision.reason, LiveLatencyReason::kWithinTolerance);
  EXPECT_DOUBLE_EQ(decision.rate, 1.0);
  EXPECT_DOUBLE_EQ(controller.CurrentRate(), 1.0);
}

TEST(LiveLatencyControllerTest, IgnoresErrorsInsideTheEntryTolerance) {
  LiveLatencyController controller(BaseConfig());
  EXPECT_EQ(controller.Update(Sample(0, 4250)).action,
            LiveLatencyAction::kHold);
  EXPECT_EQ(controller.Update(Sample(100, 3750)).action,
            LiveLatencyAction::kHold);
}

TEST(LiveLatencyControllerTest, SpeedsUpProportionallyWhenBehind) {
  LiveLatencyController controller(BaseConfig());
  const LiveLatencyDecision decision = controller.Update(Sample(0, 4500));
  EXPECT_EQ(decision.action, LiveLatencyAction::kSetRate);
  EXPECT_EQ(decision.reason, LiveLatencyReason::kCatchUp);
  EXPECT_NEAR(decision.rate, 1.025, 1e-9);
}

TEST(LiveLatencyControllerTest, SlowsDownWhenCloserThanTheTarget) {
  LiveLatencyController controller(BaseConfig());
  const LiveLatencyDecision decision = controller.Update(Sample(0, 3500));
  EXPECT_EQ(decision.action, LiveLatencyAction::kSetRate);
  EXPECT_EQ(decision.reason, LiveLatencyReason::kDrifting);
  EXPECT_NEAR(decision.rate, 0.975, 1e-9);
}

TEST(LiveLatencyControllerTest, ClampsTheRateToTheConfiguredBand) {
  LiveLatencyController controller(BaseConfig());
  const LiveLatencyDecision decision = controller.Update(Sample(0, 9000));
  EXPECT_EQ(decision.action, LiveLatencyAction::kSetRate);
  EXPECT_DOUBLE_EQ(decision.rate, 1.03);
}

TEST(LiveLatencyControllerTest, KeepsCorrectingUntilInsideTheExitTolerance) {
  LiveLatencyController controller(BaseConfig());
  EXPECT_EQ(controller.Update(Sample(0, 4400)).action,
            LiveLatencyAction::kSetRate);
  const LiveLatencyDecision middle = controller.Update(Sample(100, 4200));
  EXPECT_EQ(middle.action, LiveLatencyAction::kSetRate);
  EXPECT_EQ(middle.reason, LiveLatencyReason::kCatchUp);
  EXPECT_NEAR(middle.rate, 1.01, 1e-9);
  const LiveLatencyDecision done = controller.Update(Sample(200, 4050));
  EXPECT_EQ(done.action, LiveLatencyAction::kSetRate);
  EXPECT_EQ(done.reason, LiveLatencyReason::kWithinTolerance);
  EXPECT_DOUBLE_EQ(done.rate, 1.0);
  EXPECT_EQ(controller.Update(Sample(300, 4250)).action,
            LiveLatencyAction::kHold);
}

TEST(LiveLatencyControllerTest, DoesNotRepeatAnUnchangedRate) {
  LiveLatencyController controller(BaseConfig());
  EXPECT_EQ(controller.Update(Sample(0, 9000)).action,
            LiveLatencyAction::kSetRate);
  const LiveLatencyDecision again = controller.Update(Sample(100, 9000));
  EXPECT_EQ(again.action, LiveLatencyAction::kHold);
  EXPECT_DOUBLE_EQ(again.rate, 1.03);
}

TEST(LiveLatencyControllerTest, SeeksToTheTargetBeyondTheMaximum) {
  LiveLatencyController controller(BaseConfig());
  EXPECT_EQ(controller.Update(Sample(0, 9000)).action,
            LiveLatencyAction::kSetRate);
  const LiveLatencyDecision decision = controller.Update(Sample(100, 12001));
  EXPECT_EQ(decision.action, LiveLatencyAction::kSeekToLive);
  EXPECT_EQ(decision.reason, LiveLatencyReason::kExceededMaximum);
  EXPECT_EQ(decision.seek_latency_ms, 4000);
  EXPECT_DOUBLE_EQ(decision.rate, 1.0);
  EXPECT_DOUBLE_EQ(controller.CurrentRate(), 1.0);
}

TEST(LiveLatencyControllerTest, ExactlyTheMaximumIsNotASeek) {
  LiveLatencyController controller(BaseConfig());
  EXPECT_EQ(controller.Update(Sample(0, 12000)).action,
            LiveLatencyAction::kSetRate);
}

TEST(LiveLatencyControllerTest, WaitsOutTheSeekCooldownWithRateOnly) {
  LiveLatencyController controller(BaseConfig());
  EXPECT_EQ(controller.Update(Sample(1000, 13000)).action,
            LiveLatencyAction::kSeekToLive);
  const LiveLatencyDecision during = controller.Update(Sample(3000, 13000));
  EXPECT_EQ(during.action, LiveLatencyAction::kSetRate);
  EXPECT_DOUBLE_EQ(during.rate, 1.03);
  EXPECT_EQ(controller.Update(Sample(5999, 13000)).action,
            LiveLatencyAction::kHold);
  EXPECT_EQ(controller.Update(Sample(6000, 13000)).action,
            LiveLatencyAction::kSeekToLive);
}

TEST(LiveLatencyControllerTest, GrowsTheTargetAfterEachRebuffer) {
  LiveLatencyController controller(BaseConfig());
  controller.OnRebuffer();
  EXPECT_EQ(controller.TargetLatencyMs(), 4500);
  controller.OnRebuffer();
  EXPECT_EQ(controller.TargetLatencyMs(), 5000);
  const LiveLatencyDecision decision = controller.Update(Sample(0, 4000));
  EXPECT_EQ(decision.action, LiveLatencyAction::kSetRate);
  EXPECT_EQ(decision.reason, LiveLatencyReason::kDrifting);
  EXPECT_LT(decision.rate, 1.0);
}

TEST(LiveLatencyControllerTest, NeverGrowsTheTargetPastTheMaximum) {
  LiveLatencyConfig config = BaseConfig();
  config.rebuffer_growth_ms = 5000;
  LiveLatencyController controller(config);
  controller.OnRebuffer();
  controller.OnRebuffer();
  controller.OnRebuffer();
  EXPECT_EQ(controller.TargetLatencyMs(), 12000);
  EXPECT_EQ(controller.Update(Sample(0, 12001)).seek_latency_ms, 12000);
}

TEST(LiveLatencyControllerTest, SlowsDownWhileTheBufferIsLow) {
  LiveLatencyController controller(BaseConfig());
  const LiveLatencyDecision low = controller.Update(Sample(0, 4500, 400));
  EXPECT_EQ(low.action, LiveLatencyAction::kSetRate);
  EXPECT_EQ(low.reason, LiveLatencyReason::kLowBuffer);
  EXPECT_DOUBLE_EQ(low.rate, 0.97);
  EXPECT_EQ(controller.Update(Sample(100, 4500, 800)).reason,
            LiveLatencyReason::kLowBuffer);
  const LiveLatencyDecision resumed =
      controller.Update(Sample(200, 4500, 1000));
  EXPECT_EQ(resumed.reason, LiveLatencyReason::kCatchUp);
  EXPECT_NEAR(resumed.rate, 1.025, 1e-9);
}

TEST(LiveLatencyControllerTest, SlowsDownWhenCloserThanTheMinimum) {
  LiveLatencyController controller(BaseConfig());
  const LiveLatencyDecision decision = controller.Update(Sample(0, 1900));
  EXPECT_EQ(decision.action, LiveLatencyAction::kSetRate);
  EXPECT_EQ(decision.reason, LiveLatencyReason::kBelowMinimum);
  EXPECT_DOUBLE_EQ(decision.rate, 0.97);
}

TEST(LiveLatencyControllerTest, SeeksInsteadOfChangingRateWithoutPortSupport) {
  LiveLatencyConfig config = BaseConfig();
  config.rate_supported = false;
  LiveLatencyController controller(config);
  const LiveLatencyDecision near_target = controller.Update(Sample(0, 9000));
  EXPECT_EQ(near_target.action, LiveLatencyAction::kHold);
  EXPECT_EQ(near_target.reason, LiveLatencyReason::kRateUnsupported);
  EXPECT_DOUBLE_EQ(near_target.rate, 1.0);
  EXPECT_EQ(controller.Update(Sample(100, 12500)).action,
            LiveLatencyAction::kSeekToLive);
}

TEST(LiveLatencyControllerTest, DisabledCatchUpOnlySeeks) {
  LiveLatencyConfig config = BaseConfig();
  config.catchup_enabled = false;
  LiveLatencyController controller(config);
  const LiveLatencyDecision decision = controller.Update(Sample(0, 9000));
  EXPECT_EQ(decision.action, LiveLatencyAction::kHold);
  EXPECT_EQ(decision.reason, LiveLatencyReason::kCatchupDisabled);
  EXPECT_EQ(controller.Update(Sample(100, 12500)).action,
            LiveLatencyAction::kSeekToLive);
}

TEST(LiveLatencyControllerTest, QuantisesTheRateToThePortStep) {
  LiveLatencyConfig config = BaseConfig();
  config.min_rate = 0.9;
  config.max_rate = 1.1;
  config.rate_step = 0.05;
  LiveLatencyController controller(config);
  const LiveLatencyDecision up = controller.Update(Sample(0, 4600));
  EXPECT_EQ(up.action, LiveLatencyAction::kSetRate);
  EXPECT_NEAR(up.rate, 1.05, 1e-9);
}

TEST(LiveLatencyControllerTest, ReachesABandEdgeThatIsAMultipleOfTheStep) {
  LiveLatencyConfig config = BaseConfig();
  config.min_rate = 0.9;
  config.max_rate = 1.1;
  config.rate_step = 0.05;
  LiveLatencyController controller(config);
  const LiveLatencyDecision up = controller.Update(Sample(0, 9000));
  EXPECT_EQ(up.action, LiveLatencyAction::kSetRate);
  EXPECT_DOUBLE_EQ(up.rate, 1.1);
}

TEST(LiveLatencyControllerTest, StaysAtNormalSpeedWhenTheStepSkipsTheBand) {
  LiveLatencyConfig config = BaseConfig();
  config.rate_step = 0.1;
  LiveLatencyController controller(config);
  const LiveLatencyDecision decision = controller.Update(Sample(0, 9000));
  EXPECT_EQ(decision.action, LiveLatencyAction::kHold);
  EXPECT_DOUBLE_EQ(decision.rate, 1.0);
}

TEST(LiveLatencyControllerTest, NeverStepsAcrossNormalSpeed) {
  LiveLatencyConfig config = BaseConfig();
  config.min_rate = 0.97;
  config.max_rate = 1.03;
  config.rate_step = 0.06;
  LiveLatencyController slowing(config);
  EXPECT_DOUBLE_EQ(slowing.Update(Sample(0, 3500)).rate, 1.0);
  config.rate_step = 0.07;
  LiveLatencyController catching_up(config);
  EXPECT_DOUBLE_EQ(catching_up.Update(Sample(0, 4500)).rate, 1.0);
}

TEST(LiveLatencyControllerTest, UserSeekClearsTheHysteresisState) {
  LiveLatencyController controller(BaseConfig());
  EXPECT_EQ(controller.Update(Sample(0, 4400)).action,
            LiveLatencyAction::kSetRate);
  controller.OnSeek();
  EXPECT_EQ(controller.Update(Sample(100, 4200)).action,
            LiveLatencyAction::kSetRate);
  EXPECT_EQ(controller.Update(Sample(200, 4200)).action,
            LiveLatencyAction::kHold);
}

struct Simulation {
  std::int64_t elapsed_ms = 0;
  std::int64_t latency_ms = 0;
  double min_rate_seen = 1.0;
  double max_rate_seen = 1.0;
  int seeks = 0;
  int rate_changes = 0;
};

Simulation Simulate(LiveLatencyController& controller,
                    std::int64_t start_latency_ms, std::int64_t duration_ms,
                    std::int64_t step_ms) {
  Simulation result;
  auto latency = static_cast<double>(start_latency_ms);
  double rate = 1.0;
  for (std::int64_t now = 0; now < duration_ms; now += step_ms) {
    const auto reported = static_cast<std::int64_t>(std::llround(latency));
    const LiveLatencyDecision decision = controller.Update(
        Sample(now, reported, std::max<std::int64_t>(reported - 1000, 0)));
    if (decision.action == LiveLatencyAction::kSeekToLive) {
      ++result.seeks;
      latency = static_cast<double>(decision.seek_latency_ms);
      rate = decision.rate;
    } else if (decision.action == LiveLatencyAction::kSetRate) {
      ++result.rate_changes;
      rate = decision.rate;
    }
    result.min_rate_seen = std::min(result.min_rate_seen, rate);
    result.max_rate_seen = std::max(result.max_rate_seen, rate);
    latency += (1.0 - rate) * static_cast<double>(step_ms);
  }
  result.elapsed_ms = duration_ms;
  result.latency_ms = std::llround(latency);
  return result;
}

TEST(LiveLatencyControllerSimulationTest, ConvergesFromBehindWithoutSeeking) {
  LiveLatencyController controller(BaseConfig());
  const Simulation result = Simulate(controller, 9000, 240000, 100);
  EXPECT_EQ(result.seeks, 0);
  EXPECT_LE(std::llabs(result.latency_ms - 4000), 300);
  EXPECT_GE(result.min_rate_seen, 0.97);
  EXPECT_LE(result.max_rate_seen, 1.03);
}

TEST(LiveLatencyControllerSimulationTest, ConvergesFromTooCloseToTheEdge) {
  LiveLatencyController controller(BaseConfig());
  const Simulation result = Simulate(controller, 1500, 120000, 100);
  EXPECT_EQ(result.seeks, 0);
  EXPECT_LE(std::llabs(result.latency_ms - 4000), 300);
  EXPECT_GE(result.min_rate_seen, 0.97);
}

TEST(LiveLatencyControllerSimulationTest, SeeksOnceWhenFarBeyondTheMaximum) {
  LiveLatencyController controller(BaseConfig());
  const Simulation result = Simulate(controller, 40000, 60000, 100);
  EXPECT_EQ(result.seeks, 1);
  EXPECT_LE(std::llabs(result.latency_ms - 4000), 300);
}

TEST(LiveLatencyControllerSimulationTest, SettlesWithFewRateChanges) {
  LiveLatencyController controller(BaseConfig());
  const Simulation result = Simulate(controller, 6000, 300000, 100);
  EXPECT_LT(result.rate_changes, 400);
  EXPECT_LE(std::llabs(result.latency_ms - 4000), 300);
}

TEST(LiveLatencyControllerSimulationTest, SettlesAtAGrownTargetAfterRebuffer) {
  LiveLatencyController controller(BaseConfig());
  controller.OnRebuffer();
  controller.OnRebuffer();
  const Simulation result = Simulate(controller, 4000, 180000, 100);
  EXPECT_EQ(result.seeks, 0);
  EXPECT_LE(std::llabs(result.latency_ms - 5000), 300);
}

TEST(LiveLatencyConfigTest, ValidatesTheBandsAndTolerances) {
  EXPECT_TRUE(ValidateLiveLatencyConfig(BaseConfig()));
  LiveLatencyConfig config = BaseConfig();
  config.min_latency_ms = 5000;
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
  config = BaseConfig();
  config.max_latency_ms = 3000;
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
  config = BaseConfig();
  config.min_rate = 1.1;
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
  config = BaseConfig();
  config.max_rate = 0.9;
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
  config = BaseConfig();
  config.max_rate = 5.0;
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
  config = BaseConfig();
  config.exit_tolerance_ms = config.enter_tolerance_ms + 1;
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
  config = BaseConfig();
  config.rate_per_second_of_error = 0.0;
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
  config = BaseConfig();
  config.low_buffer_resume_ms = config.low_buffer_ms - 1;
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
  config = BaseConfig();
  config.rate_step = std::nan("");
  EXPECT_FALSE(ValidateLiveLatencyConfig(config));
}

TEST(LiveLatencyConfigTest, ReadsTheSettingDefaults) {
  const absl::StatusOr<LiveLatencyConfig> config = ResolveLiveLatencyConfig(
      SnapshotWith([](settings::Store&) {}), LiveManifestSignals{});
  ASSERT_TRUE(config.ok());
  EXPECT_EQ(config->target_latency_ms, 3500);
  EXPECT_EQ(config->min_latency_ms, 2000);
  EXPECT_EQ(config->max_latency_ms, 10000);
  EXPECT_DOUBLE_EQ(config->min_rate, 0.97);
  EXPECT_DOUBLE_EQ(config->max_rate, 1.03);
}

TEST(LiveLatencyConfigTest, ManifestTargetBeatsTheDefault) {
  LiveManifestSignals manifest;
  manifest.target_latency_ms = 6000;
  const absl::StatusOr<LiveLatencyConfig> config =
      ResolveLiveLatencyConfig(SnapshotWith([](settings::Store&) {}), manifest);
  ASSERT_TRUE(config.ok());
  EXPECT_EQ(config->target_latency_ms, 6000);
}

TEST(LiveLatencyConfigTest, ExplicitTargetBeatsTheManifest) {
  LiveManifestSignals manifest;
  manifest.target_latency_ms = 6000;
  const absl::StatusOr<LiveLatencyConfig> config = ResolveLiveLatencyConfig(
      SnapshotWith([](settings::Store& store) {
        EXPECT_TRUE(store
                        .Set(settings::Layer::kSource,
                             settings::kLiveTargetLatencyMs,
                             absl::Milliseconds(5000))
                        .ok());
      }),
      manifest);
  ASSERT_TRUE(config.ok());
  EXPECT_EQ(config->target_latency_ms, 5000);
}

TEST(LiveLatencyConfigTest, ThreeTargetDurationsIsTheLastFallback) {
  LiveManifestSignals manifest;
  manifest.target_segment_duration_ms = 2000;
  const absl::StatusOr<LiveLatencyConfig> config =
      ResolveLiveLatencyConfig(SnapshotWith([](settings::Store&) {}), manifest);
  ASSERT_TRUE(config.ok());
  EXPECT_EQ(config->target_latency_ms, 6000);

  manifest.target_latency_ms = 7000;
  const absl::StatusOr<LiveLatencyConfig> signalled =
      ResolveLiveLatencyConfig(SnapshotWith([](settings::Store&) {}), manifest);
  ASSERT_TRUE(signalled.ok());
  EXPECT_EQ(signalled->target_latency_ms, 7000);
}

TEST(LiveLatencyConfigTest, WidensTheDefaultBandAroundAManifestTarget) {
  LiveManifestSignals manifest;
  manifest.target_latency_ms = 1000;
  const absl::StatusOr<LiveLatencyConfig> low =
      ResolveLiveLatencyConfig(SnapshotWith([](settings::Store&) {}), manifest);
  ASSERT_TRUE(low.ok());
  EXPECT_EQ(low->min_latency_ms, 1000);

  manifest.target_latency_ms = 30000;
  const absl::StatusOr<LiveLatencyConfig> high =
      ResolveLiveLatencyConfig(SnapshotWith([](settings::Store&) {}), manifest);
  ASSERT_TRUE(high.ok());
  EXPECT_EQ(high->max_latency_ms, 30000);
}

TEST(LiveLatencyConfigTest, ClampsAManifestTargetIntoAnExplicitBand) {
  LiveManifestSignals manifest;
  manifest.target_latency_ms = 30000;
  const absl::StatusOr<LiveLatencyConfig> config = ResolveLiveLatencyConfig(
      SnapshotWith([](settings::Store& store) {
        EXPECT_TRUE(store
                        .Set(settings::Layer::kIntegrator,
                             settings::kLiveMaxLatencyMs,
                             absl::Milliseconds(8000))
                        .ok());
      }),
      manifest);
  ASSERT_TRUE(config.ok());
  EXPECT_EQ(config->target_latency_ms, 8000);
  EXPECT_EQ(config->max_latency_ms, 8000);
}

TEST(LiveLatencyConfigTest, RejectsAnExplicitBandOutOfOrder) {
  const absl::StatusOr<LiveLatencyConfig> config = ResolveLiveLatencyConfig(
      SnapshotWith([](settings::Store& store) {
        EXPECT_TRUE(store
                        .Set(settings::Layer::kIntegrator,
                             settings::kLiveTargetLatencyMs,
                             absl::Milliseconds(3000))
                        .ok());
        EXPECT_TRUE(store
                        .Set(settings::Layer::kIntegrator,
                             settings::kLiveMinLatencyMs,
                             absl::Milliseconds(4000))
                        .ok());
      }),
      LiveManifestSignals{});
  EXPECT_FALSE(config.ok());
  EXPECT_EQ(config.status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(LiveLatencyConfigTest, ManifestMayNarrowButNeverWidenTheRateBand) {
  LiveManifestSignals manifest;
  manifest.min_rate = 0.99;
  manifest.max_rate = 1.02;
  const absl::StatusOr<LiveLatencyConfig> narrowed =
      ResolveLiveLatencyConfig(SnapshotWith([](settings::Store&) {}), manifest);
  ASSERT_TRUE(narrowed.ok());
  EXPECT_DOUBLE_EQ(narrowed->min_rate, 0.99);
  EXPECT_DOUBLE_EQ(narrowed->max_rate, 1.02);

  manifest.min_rate = 0.8;
  manifest.max_rate = 1.5;
  const absl::StatusOr<LiveLatencyConfig> widened =
      ResolveLiveLatencyConfig(SnapshotWith([](settings::Store&) {}), manifest);
  ASSERT_TRUE(widened.ok());
  EXPECT_DOUBLE_EQ(widened->min_rate, 0.97);
  EXPECT_DOUBLE_EQ(widened->max_rate, 1.03);
}

TEST(LiveLatencyConfigTest, ManifestRatesAboveNormalKeepNormalInTheBand) {
  LiveManifestSignals manifest;
  manifest.min_rate = 1.01;
  manifest.max_rate = 0.99;
  const absl::StatusOr<LiveLatencyConfig> config =
      ResolveLiveLatencyConfig(SnapshotWith([](settings::Store&) {}), manifest);
  ASSERT_TRUE(config.ok());
  EXPECT_DOUBLE_EQ(config->min_rate, 1.0);
  EXPECT_DOUBLE_EQ(config->max_rate, 1.0);
}

TEST(LiveManifestSignalsTest, LowLatencyPrefersPartHoldBack) {
  manifest::LiveInfo live;
  live.part_hold_back = penumbra::TimeDelta::FromMilliseconds(1500);
  live.hold_back = penumbra::TimeDelta::FromMilliseconds(9000);
  live.suggested_presentation_delay =
      penumbra::TimeDelta::FromMilliseconds(7000);
  live.target_segment_duration = penumbra::TimeDelta::FromMilliseconds(3000);
  EXPECT_EQ(ReadLiveManifestSignals(live, true).target_latency_ms, 1500);
  EXPECT_EQ(ReadLiveManifestSignals(live, false).target_latency_ms, 9000);
  EXPECT_EQ(ReadLiveManifestSignals(live, false).target_segment_duration_ms,
            3000);
}

TEST(LiveManifestSignalsTest, FallsBackToSuggestedPresentationDelay) {
  manifest::LiveInfo live;
  live.suggested_presentation_delay =
      penumbra::TimeDelta::FromMilliseconds(7000);
  EXPECT_EQ(ReadLiveManifestSignals(live, true).target_latency_ms, 7000);
  EXPECT_EQ(ReadLiveManifestSignals(live, false).target_latency_ms, 7000);
}

TEST(LiveManifestSignalsTest, IgnoresUnknownAndNonPositiveValues) {
  manifest::LiveInfo live;
  live.part_hold_back = penumbra::TimeDelta::Unknown();
  live.hold_back = penumbra::TimeDelta::Zero();
  live.suggested_presentation_delay = penumbra::TimeDelta::Infinite();
  live.target_segment_duration = penumbra::TimeDelta::FromMilliseconds(-5);
  const LiveManifestSignals signals = ReadLiveManifestSignals(live, true);
  EXPECT_FALSE(signals.target_latency_ms.has_value());
  EXPECT_FALSE(signals.target_segment_duration_ms.has_value());
}

TEST(LiveManifestSignalsTest, ServiceDescriptionOutranksOtherSignals) {
  manifest::LiveInfo live;
  live.suggested_presentation_delay =
      penumbra::TimeDelta::FromMilliseconds(7000);
  live.part_hold_back = penumbra::TimeDelta::FromMilliseconds(1500);
  manifest::LiveServiceDescription service;
  service.latency_target = penumbra::TimeDelta::FromMilliseconds(3500);
  service.latency_min = penumbra::TimeDelta::FromMilliseconds(2000);
  service.latency_max = penumbra::TimeDelta::FromMilliseconds(9000);
  service.playback_rate_min = 0.96;
  service.playback_rate_max = 1.04;
  live.service_description = service;
  const LiveManifestSignals signals = ReadLiveManifestSignals(live, true);
  EXPECT_EQ(signals.target_latency_ms, 3500);
  EXPECT_EQ(signals.min_latency_ms, 2000);
  EXPECT_EQ(signals.max_latency_ms, 9000);
  EXPECT_EQ(signals.min_rate, 0.96);
  EXPECT_EQ(signals.max_rate, 1.04);
}

TEST(LiveManifestSignalsTest, PartialServiceDescriptionKeepsOtherTargets) {
  manifest::LiveInfo live;
  live.suggested_presentation_delay =
      penumbra::TimeDelta::FromMilliseconds(7000);
  manifest::LiveServiceDescription service;
  service.latency_max = penumbra::TimeDelta::FromMilliseconds(9000);
  live.service_description = service;
  const LiveManifestSignals signals = ReadLiveManifestSignals(live, false);
  EXPECT_EQ(signals.target_latency_ms, 7000);
  EXPECT_EQ(signals.max_latency_ms, 9000);
  EXPECT_FALSE(signals.min_latency_ms.has_value());
}

TEST(LiveManifestSignalsTest, ServiceDescriptionCanBeSwitchedOff) {
  manifest::LiveInfo live;
  live.suggested_presentation_delay =
      penumbra::TimeDelta::FromMilliseconds(7000);
  manifest::LiveServiceDescription service;
  service.latency_target = penumbra::TimeDelta::FromMilliseconds(3500);
  service.playback_rate_max = 1.04;
  live.service_description = service;
  const LiveManifestSignals signals =
      ReadLiveManifestSignals(live, false, false);
  EXPECT_EQ(signals.target_latency_ms, 7000);
  EXPECT_FALSE(signals.max_rate.has_value());
}

manifest::LiveInfo ServiceDescribedLive() {
  manifest::LiveInfo live;
  live.suggested_presentation_delay =
      penumbra::TimeDelta::FromMilliseconds(7000);
  manifest::LiveServiceDescription service;
  service.latency_target = penumbra::TimeDelta::FromMilliseconds(3500);
  service.latency_min = penumbra::TimeDelta::FromMilliseconds(2000);
  service.latency_max = penumbra::TimeDelta::FromMilliseconds(9000);
  service.playback_rate_min = 0.98;
  service.playback_rate_max = 1.02;
  live.service_description = service;
  return live;
}

TEST(LiveManifestSignalsTest, SettingSwitchesTheServiceDescriptionOff) {
  const manifest::LiveInfo live = ServiceDescribedLive();
  const settings::Snapshot defaults = SnapshotWith([](settings::Store&) {});
  EXPECT_EQ(ReadLiveManifestSignals(live, false, defaults).target_latency_ms,
            3500);
  const settings::Snapshot off = SnapshotWith([](settings::Store& store) {
    EXPECT_TRUE(store
                    .Set(settings::Layer::kIntegrator,
                         settings::kDashLlUseServiceDescription, false)
                    .ok());
  });
  EXPECT_EQ(ReadLiveManifestSignals(live, false, off).target_latency_ms, 7000);
}

TEST(LiveLatencyConfigTest, ServiceDescriptionDrivesTheResolvedConfig) {
  const manifest::LiveInfo live = ServiceDescribedLive();
  const settings::Snapshot snapshot = SnapshotWith([](settings::Store&) {});
  const absl::StatusOr<LiveLatencyConfig> config = ResolveLiveLatencyConfig(
      snapshot, ReadLiveManifestSignals(live, false, snapshot));
  ASSERT_TRUE(config.ok());
  EXPECT_EQ(config->target_latency_ms, 3500);
  EXPECT_EQ(config->min_latency_ms, 2000);
  EXPECT_EQ(config->max_latency_ms, 9000);
  EXPECT_DOUBLE_EQ(config->min_rate, 0.98);
  EXPECT_DOUBLE_EQ(config->max_rate, 1.02);
}

TEST(LiveLatencyConfigTest, AppTargetOverridesTheServiceDescription) {
  const manifest::LiveInfo live = ServiceDescribedLive();
  const settings::Snapshot snapshot = SnapshotWith([](settings::Store& store) {
    EXPECT_TRUE(store
                    .Set(settings::Layer::kIntegrator,
                         settings::kLiveTargetLatencyMs,
                         absl::Milliseconds(5000))
                    .ok());
  });
  const absl::StatusOr<LiveLatencyConfig> config = ResolveLiveLatencyConfig(
      snapshot, ReadLiveManifestSignals(live, false, snapshot));
  ASSERT_TRUE(config.ok());
  EXPECT_EQ(config->target_latency_ms, 5000);
  EXPECT_EQ(config->min_latency_ms, 2000);
  EXPECT_EQ(config->max_latency_ms, 9000);
}

TEST(LiveLatencyNamesTest, NamesEveryActionAndReason) {
  EXPECT_EQ(ToString(LiveLatencyAction::kHold), "hold");
  EXPECT_EQ(ToString(LiveLatencyAction::kSetRate), "set_rate");
  EXPECT_EQ(ToString(LiveLatencyAction::kSeekToLive), "seek_to_live");
  EXPECT_EQ(ToString(LiveLatencyReason::kWithinTolerance), "within_tolerance");
  EXPECT_EQ(ToString(LiveLatencyReason::kCatchUp), "catch_up");
  EXPECT_EQ(ToString(LiveLatencyReason::kDrifting), "drifting");
  EXPECT_EQ(ToString(LiveLatencyReason::kLowBuffer), "low_buffer");
  EXPECT_EQ(ToString(LiveLatencyReason::kBelowMinimum), "below_minimum");
  EXPECT_EQ(ToString(LiveLatencyReason::kExceededMaximum), "exceeded_maximum");
  EXPECT_EQ(ToString(LiveLatencyReason::kRateUnsupported), "rate_unsupported");
  EXPECT_EQ(ToString(LiveLatencyReason::kCatchupDisabled), "catchup_disabled");
}

}
}
