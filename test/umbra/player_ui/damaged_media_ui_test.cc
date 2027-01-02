#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

#include "absl/time/time.h"
#include "fake_data_source.h"
#include "gtest/gtest.h"
#include "mkv_builder.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "player_fixture.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/url_redactor.h"
#include "umbra/pipeline/progressive_source.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/events.h"
#include "umbra/player/player.h"
#include "umbra/player_ui/player_ui_adapter.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::player_ui {
namespace {

class DamagedMediaUiTest : public player::test::PlayerFixture {
 protected:
  void Drive() {
    Create();
    ASSERT_NE(player_, nullptr);
    Do([this] {
      AttachUi();
      warning_subscription_ = player_->AddEventListener<player::WarningEvent>(
          [this](const player::WarningEvent&) { ++warnings_; });
      ended_subscription_ = player_->AddEventListener<player::EndedEvent>(
          [this](const player::EndedEvent&) { ++ended_events_; });
    });
  }

  void ReattachUi() {
    Do([this] {
      driver_.reset();
      adapter_.reset();
      AttachUi();
    });
  }

  void TearDown() override {
    Do([this] {
      warning_subscription_.Cancel();
      ended_subscription_.Cancel();
      driver_.reset();
      adapter_.reset();
    });
    PlayerFixture::TearDown();
  }

  int warnings_ = 0;
  int ended_events_ = 0;
  std::unique_ptr<ui::UiDriver> driver_;

 private:
  void AttachUi() {
    adapter_ = std::make_unique<PlayerUiAdapter>(*player_);
    driver_ = std::make_unique<ui::UiDriver>(
        env_.clock(), *adapter_,
        ui::UiDriver::Options{
            .config =
                UiConfigFromSettings(*player_, ui::Layout::kDesktop, false),
            .post_delayed_task =
                [this](std::function<void()> task, ui::Micros delay_us) {
                  EXPECT_TRUE(control_
                                  ->PostTask(std::move(task),
                                             absl::Microseconds(delay_us))
                                  .ok());
                },
            .request_frame = {},
            .host_effect_capacity = ui::kDefaultHostEffectCapacity});
  }

  std::unique_ptr<PlayerUiAdapter> adapter_;
  player::Subscription warning_subscription_;
  player::Subscription ended_subscription_;
};

TEST_F(DamagedMediaUiTest, DamagedWebmEndsWithOneWarningThatOutlivesTheUi) {
  demux::test::MkvTrackSpec video;
  video.default_duration_ns = 250'000'000;
  demux::test::MkvFileSpec spec;
  spec.duration = 2000;
  spec.tracks = {video};
  spec.cues = true;
  for (const uint64_t cluster_time : {0U, 1000U}) {
    demux::test::MkvClusterSpec cluster;
    cluster.timestamp = cluster_time;
    for (int16_t tick = 0; tick < 1000; tick += 250) {
      demux::test::MkvBlockSpec block;
      block.relative_ticks = tick;
      block.key = tick == 0;
      const auto index = static_cast<size_t>(tick / 250);
      block.frames = {demux::test::FrameBytes(1, index, 100)};
      cluster.blocks.push_back(std::move(block));
    }
    spec.clusters.push_back(std::move(cluster));
  }
  auto file = demux::test::BuildMkv(spec);
  ASSERT_EQ(file.cluster_offsets.size(), 2U);
  const auto size = file.bytes.size();
  std::ranges::fill(std::span(file.bytes).subspan(file.cluster_offsets[1]),
                    uint8_t{0x0A});
  const auto data = std::make_shared<source::test::FakeDataSource>(
      std::move(file.bytes), true, true, sequence_runner_);
  const auto deliver_reads = [this, &data] {
    for (int pass = 0; pass < 20 && data->InflightCount() != 0; ++pass) {
      data->DeliverAll();
      env_.RunUntilIdle();
    }
    EXPECT_EQ(data->InflightCount(), 0U);
  };
  source_factory_ =
      [this,
       data](std::string_view) -> std::unique_ptr<pipeline::SampleSource> {
    auto created = pipeline::ProgressiveSource::Create(
        data, sequence_runner_, std::make_shared<const base::UrlRedactor>());
    EXPECT_TRUE(created.ok()) << created.status();
    return created.ok() ? std::move(*created) : nullptr;
  };

  ASSERT_NO_FATAL_FAILURE(Drive());
  SetSrc("https://example.test/damaged.webm");
  deliver_reads();
  ASSERT_NE(Fake(), nullptr);
  StartPlayback();
  Grant(1);
  deliver_reads();
  PortState(penumbra::PlayerState::kReady);
  PortState(penumbra::PlayerState::kPresenting);
  Grant(1);
  deliver_reads();
  Grant(1);
  Dispatch();

  EXPECT_TRUE(Fake()->InputEnded(1));
  const auto& samples = Fake()->Samples();
  ASSERT_EQ(samples.size(), 4U);
  for (size_t index = 0; index < samples.size(); ++index) {
    SCOPED_TRACE(index);
    const auto& sample = samples[index];
    EXPECT_EQ(penumbra::ToMediaTime(sample.pts, penumbra::Rounding::kNearest),
              penumbra::MediaTime::FromMicroseconds(
                  static_cast<int64_t>(index) * 250'000));
    EXPECT_TRUE(std::ranges::equal(sample.data.span(),
                                   demux::test::FrameBytes(1, index, 100)));
  }
  EXPECT_EQ(warnings_, 1);
  EXPECT_EQ(ended_events_, 1);
  const auto snapshot = driver_->TakeSnapshot();
  ASSERT_NE(snapshot, nullptr);
  EXPECT_EQ(snapshot->modes.phase, ui::PlaybackPhase::kEnded);
  EXPECT_FALSE(snapshot->modes.error.has_value());
  ASSERT_TRUE(snapshot->modes.warning.has_value());
  EXPECT_EQ(snapshot->modes.warning->code, base::ErrorCode::kMediaCorrupt);
  EXPECT_EQ(snapshot->modes.warning->severity, base::ErrorSeverity::kDegraded);
  EXPECT_FALSE(snapshot->modes.warning->retryable);
  EXPECT_EQ(snapshot->modes.warning->sequence, 1U);
  EXPECT_EQ(snapshot->seek_bar.duration_us, 1'000'000);
  const auto standing = snapshot->modes.warning;
  ReattachUi();
  const auto reattached = driver_->TakeSnapshot();
  ASSERT_NE(reattached, nullptr);
  EXPECT_EQ(reattached->modes.phase, ui::PlaybackPhase::kEnded);
  EXPECT_EQ(reattached->modes.warning, standing);
  EXPECT_EQ(warnings_, 1);
  for (const auto& read : data->Log()) {
    ASSERT_LE(read.offset, size);
    EXPECT_LE(read.size, size - read.offset);
  }
}

}
}
