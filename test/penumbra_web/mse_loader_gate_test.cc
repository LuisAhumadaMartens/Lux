#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "fake_media_source.h"
#include "fake_port.h"
#include "gtest/gtest.h"
#include "ladder_fixture.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/web/mse/mse_player.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/codec/codec_string.h"
#include "umbra/fetch/backoff.h"
#include "umbra/manifest/ids.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"
#include "umbra/pipeline/adaptive_source.h"
#include "umbra/pipeline/buffer_manager.h"
#include "umbra/pipeline/media_events.h"
#include "umbra/pipeline/playback_state_machine.h"
#include "umbra/pipeline/sample_source.h"

namespace penumbra::web::test {
namespace {

using ::umbra::base::TaskPriority;
using ::umbra::base::TestTaskEnvironment;

constexpr std::int64_t kSegmentSeconds = 2;
constexpr std::int64_t kSegmentCount = 40;
constexpr std::int64_t kForwardGoalMs = 6000;
constexpr absl::Duration kStep = absl::Milliseconds(250);

std::shared_ptr<const umbra::manifest::Presentation> MakePresentation() {
  namespace manifest = umbra::manifest;
  manifest::ExplicitSegmentIndexParameters parameters;
  parameters.first_sequence_number = 0;
  for (std::int64_t sequence = 0; sequence < kSegmentCount; ++sequence) {
    manifest::Segment segment;
    segment.sequence_number = sequence;
    segment.start = MediaTime::FromSeconds(sequence * kSegmentSeconds);
    segment.duration = TimeDelta::FromSeconds(kSegmentSeconds);
    segment.uri =
        "https://cdn.example/video/" + std::to_string(sequence) + ".m4s";
    parameters.segments.push_back(std::move(segment));
  }
  auto index = manifest::ExplicitSegmentIndex::Create(std::move(parameters));
  EXPECT_TRUE(index.ok());
  manifest::Track track;
  track.id = manifest::TrackId("video");
  track.bandwidth_bps = 800'000;
  manifest::VideoTrackFormat format;
  format.width = 640;
  format.height = 360;
  format.frame_rate = Rational::Of(30, 1);
  track.format = format;
  const auto codec = umbra::codec::ParseCodecString("avc1.64001f");
  EXPECT_TRUE(codec.ok());
  if (codec.ok()) {
    track.codecs.push_back(*codec);
  }
  track.segments = manifest::SegmentIndexProvider::Resolved(*index);
  manifest::SwitchingSet set;
  set.id = manifest::SwitchingSetId("video");
  set.type = StreamType::kVideo;
  set.tracks.push_back(manifest::Freeze(std::move(track)));
  manifest::Period period;
  period.id = manifest::PeriodId("period");
  period.start = MediaTime::Zero();
  period.duration = TimeDelta::FromSeconds(kSegmentCount * kSegmentSeconds);
  period.switching_sets.push_back(manifest::Freeze(std::move(set)));
  manifest::Presentation presentation;
  presentation.protocol = manifest::Protocol::kDash;
  presentation.type = manifest::PresentationType::kStatic;
  presentation.duration = period.duration;
  presentation.periods.push_back(manifest::Freeze(std::move(period)));
  return std::make_shared<const manifest::Presentation>(
      std::move(presentation));
}

class MseFactory final : public PlayerFactory {
 public:
  MseFactory(FakeMediaSource* media, std::shared_ptr<ControlTaskRunner> control,
             const absl::Duration* clock)
      : media_(media), control_(std::move(control)), clock_(clock) {}

  absl::StatusOr<PortLimits> GetLimits() const override {
    return PortLimits{.api_version = kApiVersion,
                      .max_players = 1,
                      .truncation_guard = std::nullopt,
                      .may_refuse_start = false,
                      .playback_rates = {}};
  }

  absl::StatusOr<std::unique_ptr<Player>> CreatePlayer(
      PlayerConfig config,
      std::shared_ptr<PlayerCallbacks> callbacks) override {
    for (StreamConfig& stream : config.streams) {
      if (stream.info.type() == StreamType::kVideo) {
        stream.output_mode = OutputMode::kPunchOut;
      }
    }
    MsePlayerDependencies dependencies;
    dependencies.driver = media_->CreateDriver();
    dependencies.muxers = std::make_shared<FakeFragmentMuxerFactory>();
    dependencies.control = control_;
    dependencies.now = [clock = clock_] { return *clock; };
    return CreateMsePlayer(config, std::move(callbacks),
                           std::move(dependencies));
  }

 private:
  FakeMediaSource* media_;
  std::shared_ptr<ControlTaskRunner> control_;
  const absl::Duration* clock_;
};

class MseLoaderGateTest : public ::testing::Test {
 protected:
  MseLoaderGateTest()
      : runner_(env_.CreateSequencedTaskRunner(TaskPriority::kControl)),
        control_(std::make_shared<penumbra::test::RunnerAdapter>(runner_)),
        transport_(std::make_shared<umbra::pipeline::test::LadderTransport>(
            umbra::pipeline::test::ReadLadderSegmentFixture(),
            kSegmentSeconds)),
        factory_(&media_, control_, &clock_) {}

  void TearDown() override {
    Do([this] { machine_.reset(); });
    EXPECT_TRUE(media_.Violations().empty());
  }

  void Do(std::function<void()> task) {
    ASSERT_TRUE(control_->PostTask(std::move(task), absl::ZeroDuration()).ok());
    env_.RunUntilIdle();
  }

  void Start() {
    Do([this] {
      umbra::pipeline::PlaybackStateMachine::Config config;
      config.preroll_ms = 200;
      config.buffer.forward_goal_ms = kForwardGoalMs;
      config.buffer.start_threshold_ms = 200;
      config.buffer.rebuffer_threshold_ms = 200;
      machine_ = std::make_unique<umbra::pipeline::PlaybackStateMachine>(
          factory_, control_, config);
      machine_->Load(
          [this, buffer = config.buffer] { return CreateSource(buffer); });
      machine_->Play([](const auto&) {});
    });
    Run(12);
  }

  std::unique_ptr<umbra::pipeline::SampleSource> CreateSource(
      const umbra::pipeline::BufferManager::Config& buffer) {
    umbra::pipeline::AdaptiveSourceConfig config;
    config.presentation = MakePresentation();
    config.manifest_url = "https://cdn.example/manifest.mpd";
    config.transport = transport_;
    config.runner = runner_;
    config.clock = &env_.clock();
    config.jitter = std::make_shared<umbra::fetch::SeededJitter>(1);
    config.buffer = buffer;
    auto created = umbra::pipeline::AdaptiveSource::Create(std::move(config));
    EXPECT_TRUE(created.ok()) << created.status();
    return created.ok() ? std::unique_ptr<umbra::pipeline::SampleSource>(
                              std::move(*created))
                        : nullptr;
  }

  void Run(int steps) {
    for (int step = 0; step < steps; ++step) {
      Do([this] {
        media_.Settle();
        media_.Play(kStep);
        media_.Notify();
      });
      transport_->Pump();
      env_.RunUntilIdle();
      env_.FastForwardBy(kStep);
    }
  }

  void SetStreaming(bool streaming) {
    Do([this, streaming] { media_.SetStreaming(streaming); });
  }

  [[nodiscard]] std::size_t Requests() const {
    return transport_->Urls().size();
  }

  [[nodiscard]] bool Requested(std::int64_t sequence) const {
    return std::ranges::count(transport_->Urls(), "https://cdn.example/video/" +
                                                      std::to_string(sequence) +
                                                      ".m4s") > 0;
  }

  MediaTime Position() {
    MediaTime position = MediaTime::Unknown();
    Do([this, &position] { position = machine_->CurrentTime(); });
    return position;
  }

  std::vector<std::string> Events() {
    std::vector<std::string> names;
    Do([this, &names] {
      for (auto& entry : machine_->Events().Drain()) {
        if (auto* event = std::get_if<umbra::pipeline::MediaEvent>(&entry)) {
          names.emplace_back(umbra::pipeline::MediaEventName(event->type));
        }
      }
    });
    return names;
  }

  TestTaskEnvironment env_;
  std::shared_ptr<umbra::base::SequencedTaskRunner> runner_;
  std::shared_ptr<ControlTaskRunner> control_;
  std::shared_ptr<umbra::pipeline::test::LadderTransport> transport_;
  absl::Duration clock_ = absl::Seconds(100);
  FakeMediaSource media_{&clock_};
  MseFactory factory_;
  std::unique_ptr<umbra::pipeline::PlaybackStateMachine> machine_;
};

TEST_F(MseLoaderGateTest, NoSegmentRequestStartsWhileStreamingHasEnded) {
  Start();
  ASSERT_GT(Position(), MediaTime::Zero());

  SetStreaming(false);
  const std::size_t requests = Requests();
  Run(2);
  const MediaTime ended_at = Position();
  Run(24);
  EXPECT_EQ(Requests(), requests);
  EXPECT_GT(Position(), ended_at);

  SetStreaming(true);
  const MediaTime resumed_at = Position();
  Run(40);
  EXPECT_GT(Requests(), requests);
  EXPECT_GT(Position(), resumed_at + TimeDelta::FromSeconds(6));
}

TEST_F(MseLoaderGateTest, ASeekMadeWhileStreamingHasEndedCompletes) {
  Start();
  SetStreaming(false);
  Run(2);
  ASSERT_FALSE(Requested(30));
  static_cast<void>(Events());

  Do([this] { ASSERT_TRUE(machine_->Seek(MediaTime::FromSeconds(60)).ok()); });
  Run(24);

  EXPECT_TRUE(Requested(30));
  const std::vector<std::string> events = Events();
  EXPECT_EQ(std::ranges::count(events, "seeked"), 1);
  EXPECT_GT(Position(), MediaTime::FromSeconds(60));
}

}
}
