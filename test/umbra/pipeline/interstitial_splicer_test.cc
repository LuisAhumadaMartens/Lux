#include "umbra/pipeline/interstitial_splicer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "fake_sample_source.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/stream_info.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/pipeline/buffer_manager.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/tracks.h"

namespace umbra::pipeline {
namespace {

using penumbra::MediaTime;
using ::testing::ElementsAre;

constexpr std::uint32_t kVideo = 7;
constexpr std::uint32_t kAudio = 8;
constexpr std::uint32_t kAssetVideo = 21;
constexpr std::uint32_t kAssetAudio = 22;
constexpr penumbra::SeekTicket kTicket = 1;

penumbra::StreamConfig Video(std::uint32_t track, std::int32_t width) {
  penumbra::StreamConfig config;
  config.info.track_id = track;
  config.info.codec = penumbra::CodecId::kH264;
  config.info.codec_string = "avc1.64001f";
  config.info.time_base = penumbra::Rational::Of(1, 1000);
  penumbra::VideoInfo video;
  video.coded_width = video.display_width = width;
  video.coded_height = video.display_height = width * 9 / 16;
  config.info.format = video;
  return config;
}

penumbra::StreamConfig Audio(std::uint32_t track) {
  penumbra::StreamConfig config = Video(track, 640);
  config.info.codec = penumbra::CodecId::kAac;
  config.info.format =
      penumbra::AudioInfo{.sample_rate = 48000,
                          .channel_count = 2,
                          .channel_mask = 3,
                          .sample_format = penumbra::SampleFormat::kF32};
  return config;
}

umbra::player::AudioTrack Track(const std::string& id,
                                const std::string& language, bool enabled) {
  umbra::player::AudioTrack track;
  track.id = id;
  track.language = language;
  track.enabled = enabled;
  return track;
}

base::ErrorDetail Failure() {
  const base::ErrorCatalogueEntry* entry =
      base::FindError(base::ErrorCode::kPlayerInternal);
  return {base::ErrorCode::kPlayerInternal,
          entry->category,
          entry->severity,
          entry->retryable,
          {},
          nullptr};
}

class Recorder final : public SampleSink {
 public:
  void OnOpened(SourceDescription value) override {
    description = std::move(value);
    opened = true;
  }
  void OnOpenFailed(base::ErrorDetail detail) override {
    static_cast<void>(detail);
  }
  void OnDurationChanged(MediaTime duration) override {
    durations.push_back(duration);
  }
  void OnSamples(penumbra::SeekTicket ticket, std::uint32_t track_id,
                 std::vector<penumbra::EncodedSample> samples) override {
    EXPECT_EQ(ticket, expected_ticket);
    for (penumbra::EncodedSample& sample : samples) {
      EXPECT_EQ(sample.track_id, track_id);
      by_track[track_id].push_back(std::move(sample));
    }
  }
  void OnEndOfStream(penumbra::SeekTicket ticket,
                     std::uint32_t track_id) override {
    EXPECT_EQ(ticket, expected_ticket);
    ended.insert(track_id);
  }
  void OnSourceError(base::ErrorDetail detail) override {
    static_cast<void>(detail);
    ++errors;
  }
  [[nodiscard]] std::optional<BufferManager::Config> EffectiveBufferConfig()
      override {
    return BufferManager::Config{.forward_goal_ms = 7000,
                                 .back_goal_ms = 3000,
                                 .start_threshold_ms = 500,
                                 .rebuffer_threshold_ms = 2000,
                                 .video_max_bytes = 4096,
                                 .audio_max_bytes = 2048};
  }

  [[nodiscard]] std::vector<std::int64_t> Times(std::uint32_t track) const {
    std::vector<std::int64_t> times;
    const auto found = by_track.find(track);
    if (found == by_track.end()) {
      return times;
    }
    for (const penumbra::EncodedSample& sample : found->second) {
      times.push_back(sample.pts.value);
    }
    return times;
  }

  void Clear() {
    by_track.clear();
    ended.clear();
  }

  SourceDescription description;
  bool opened = false;
  penumbra::SeekTicket expected_ticket = kTicket;
  std::vector<MediaTime> durations;
  std::map<std::uint32_t, std::vector<penumbra::EncodedSample>> by_track;
  std::set<std::uint32_t> ended;
  int errors = 0;
};

class SplicerTest : public testing::Test {
 protected:
  void MakePrimary(std::int64_t duration_ms, std::int64_t sample_ms = 100,
                   std::int64_t keyframe_ms = 0) {
    primary_ = std::make_shared<test::SourceControl>();
    primary_->description.streams = {Video(kVideo, 640), Audio(kAudio)};
    primary_->description.duration = MediaTime::FromMilliseconds(duration_ms);
    primary_->sample_ms = sample_ms;
    primary_->keyframe_interval_ms = keyframe_ms;
    primary_->mark_access_points = keyframe_ms > 0;
  }

  std::shared_ptr<test::SourceControl> AddAsset(const std::string& uri,
                                                std::int64_t duration_ms,
                                                std::int64_t sample_ms = 100) {
    auto control = std::make_shared<test::SourceControl>();
    control->description.streams = {Video(kAssetVideo, 1280),
                                    Audio(kAssetAudio)};
    control->description.duration = MediaTime::FromMilliseconds(duration_ms);
    control->sample_ms = sample_ms;
    assets_[uri] = control;
    return control;
  }

  void Build() {
    recorder_ = std::make_shared<Recorder>();
    SpliceOptions options;
    options.batch_samples = 4;
    options.observer = [this](const SpliceEvent& event) {
      events_.push_back(event);
    };
    options.asset_source =
        [this](const std::string& uri) -> std::unique_ptr<SampleSource> {
      requested_assets_.push_back(uri);
      const auto found = assets_.find(uri);
      if (found == assets_.end()) {
        return nullptr;
      }
      return std::make_unique<test::FakeSampleSource>(found->second);
    };
    splicer_ = std::make_unique<InterstitialSplicer>(
        std::make_unique<test::FakeSampleSource>(primary_), std::move(options));
    splicer_->Open(recorder_);
    primary_->CompleteOpen();
  }

  void Settle() {
    for (auto& [uri, control] : assets_) {
      if (control->opened && completed_.insert(uri).second) {
        if (failing_.contains(uri)) {
          control->FailOpen(Failure());
        } else {
          control->CompleteOpen();
        }
      }
    }
  }

  void Run(int rounds = 60) {
    for (int round = 0; round < rounds; ++round) {
      Settle();
      for (const std::uint32_t track : {kVideo, kAudio}) {
        if (!recorder_->ended.contains(track)) {
          splicer_->RequestSamples(kTicket, track, 3);
        }
      }
    }
  }

  [[nodiscard]] std::vector<SpliceEventType> EventTypes() const {
    std::vector<SpliceEventType> types;
    types.reserve(events_.size());
    for (const SpliceEvent& event : events_) {
      types.push_back(event.type);
    }
    return types;
  }

  static std::vector<std::int64_t> Range(std::int64_t from, std::int64_t to,
                                         std::int64_t step = 100) {
    std::vector<std::int64_t> values;
    for (std::int64_t value = from; value <= to; value += step) {
      values.push_back(value);
    }
    return values;
  }

  std::shared_ptr<test::SourceControl> primary_;
  std::map<std::string, std::shared_ptr<test::SourceControl>> assets_;
  std::set<std::string> completed_;
  std::set<std::string> failing_;
  std::shared_ptr<Recorder> recorder_;
  std::unique_ptr<InterstitialSplicer> splicer_;
  std::vector<SpliceEvent> events_;
  std::vector<std::string> requested_assets_;
};

TEST_F(SplicerTest, PassesThroughWhenNoBreakIsExpected) {
  MakePrimary(1000);
  Build();
  Run();
  EXPECT_THAT(recorder_->Times(kVideo),
              ElementsAre(0, 100, 200, 300, 400, 500, 600, 700, 800, 900));
  EXPECT_EQ(recorder_->ended, (std::set<std::uint32_t>{kVideo, kAudio}));
  EXPECT_EQ(recorder_->description.duration, MediaTime::FromMilliseconds(1000));
}

TEST_F(SplicerTest, InsertsAnAssetAndShiftsThePrimaryAfterIt) {
  MakePrimary(3000);
  AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(500)}})
          .ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 3400));
  EXPECT_EQ(recorder_->Times(kAudio), Range(0, 3400));
  EXPECT_EQ(recorder_->ended, (std::set<std::uint32_t>{kVideo, kAudio}));
  EXPECT_THAT(EventTypes(), ElementsAre(SpliceEventType::kBreakStarted,
                                        SpliceEventType::kAssetStarted,
                                        SpliceEventType::kAssetEnded,
                                        SpliceEventType::kBreakEnded));
  ASSERT_FALSE(recorder_->durations.empty());
  EXPECT_EQ(recorder_->durations.back(), MediaTime::FromMilliseconds(3500));
  const std::vector<SpliceBreakState> states = splicer_->Breaks();
  ASSERT_EQ(states.size(), 1U);
  EXPECT_EQ(states[0].stage, SpliceStage::kDone);
  EXPECT_EQ(states[0].presentation_start, MediaTime::FromMilliseconds(1000));
  EXPECT_EQ(states[0].presentation_end, MediaTime::FromMilliseconds(1500));
  EXPECT_EQ(states[0].primary_resume, MediaTime::FromMilliseconds(1000));
}

TEST_F(SplicerTest, PrimaryAndAssetSourcesReadTheBufferConfigOfThePlayer) {
  MakePrimary(3000);
  const std::shared_ptr<test::SourceControl> asset = AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(500)}})
          .ok());
  Run();

  for (const std::shared_ptr<SampleSink>& sink :
       {primary_->sink, asset->sink}) {
    ASSERT_NE(sink, nullptr);
    const std::optional<BufferManager::Config> config =
        sink->EffectiveBufferConfig();
    ASSERT_TRUE(config.has_value());
    EXPECT_EQ(config->forward_goal_ms, 7000);
    EXPECT_EQ(config->video_max_bytes, 4096U);
  }
}

TEST_F(SplicerTest, RewritesTrackIdsAndMarksConfigurationAndDiscontinuity) {
  MakePrimary(2000);
  AddAsset("ad", 300);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_->Resolve("b", {{.uri = "ad", .declared_duration = {}}}).ok());
  Run();
  const auto& video = recorder_->by_track.at(kVideo);
  ASSERT_GE(video.size(), 15U);
  const penumbra::EncodedSample& first_ad = video[10];
  EXPECT_EQ(first_ad.pts.value, 1000);
  EXPECT_TRUE(first_ad.discontinuity);
  ASSERT_NE(first_ad.config_change, nullptr);
  EXPECT_EQ(first_ad.config_change->track_id, kVideo);
  EXPECT_EQ(
      std::get<penumbra::VideoInfo>(first_ad.config_change->format).coded_width,
      1280);
  EXPECT_FALSE(video[11].discontinuity);
  const penumbra::EncodedSample& resumed = video[13];
  EXPECT_EQ(resumed.pts.value, 1300);
  EXPECT_TRUE(resumed.discontinuity);
  ASSERT_NE(resumed.config_change, nullptr);
  EXPECT_EQ(
      std::get<penumbra::VideoInfo>(resumed.config_change->format).coded_width,
      640);
}

TEST_F(SplicerTest, ReplacesPrimaryContentWhenTheResumeOffsetCoversTheAsset) {
  MakePrimary(3000);
  AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(
      splicer_
          ->Expect({.id = "b",
                    .start = MediaTime::FromMilliseconds(1000),
                    .resume_offset = penumbra::TimeDelta::FromMilliseconds(500),
                    .playout_limit = penumbra::TimeDelta::Unknown()})
          .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(500)}})
          .ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 2900));
  EXPECT_EQ(recorder_->Times(kAudio), Range(0, 2900));
  EXPECT_EQ(splicer_->Breaks()[0].primary_resume,
            MediaTime::FromMilliseconds(1500));
}

TEST_F(SplicerTest, ResumesAtTheNextAccessPointAndCorrectsTheTimeline) {
  MakePrimary(5000, 100, 1000);
  AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(
      splicer_
          ->Expect({.id = "b",
                    .start = MediaTime::FromMilliseconds(1000),
                    .resume_offset = penumbra::TimeDelta::FromMilliseconds(500),
                    .playout_limit = penumbra::TimeDelta::Unknown()})
          .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(500)}})
          .ok());
  Run(120);
  std::vector<std::int64_t> expected = Range(0, 1400);
  for (std::int64_t time = 1500; time <= 4400; time += 100) {
    expected.push_back(time);
  }
  EXPECT_EQ(recorder_->Times(kVideo), expected);
  EXPECT_EQ(recorder_->Times(kAudio), expected);
  const std::vector<SpliceBreakState> states = splicer_->Breaks();
  EXPECT_EQ(states[0].primary_resume, MediaTime::FromMilliseconds(2000));
  EXPECT_EQ(states[0].presentation_end, MediaTime::FromMilliseconds(1500));
  EXPECT_EQ(recorder_->durations.back(), MediaTime::FromMilliseconds(4500));
}

TEST_F(SplicerTest, HoldsThePrimaryAtTheBreakUntilItIsResolved) {
  MakePrimary(2000);
  AddAsset("ad", 300);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 900));
  EXPECT_TRUE(recorder_->ended.empty());
  ASSERT_TRUE(
      splicer_->Resolve("b", {{.uri = "ad", .declared_duration = {}}}).ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 2200));
  EXPECT_EQ(recorder_->ended.size(), 2U);
}

TEST_F(SplicerTest, ACancelledBreakLetsThePrimaryContinueUnchanged) {
  MakePrimary(2000);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  Run();
  ASSERT_EQ(recorder_->Times(kVideo), Range(0, 900));
  ASSERT_TRUE(splicer_->Cancel("b").ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 1900));
  EXPECT_EQ(recorder_->ended.size(), 2U);
  EXPECT_EQ(splicer_->Breaks()[0].stage, SpliceStage::kCancelled);
}

TEST_F(SplicerTest, CutsAssetsAtThePlayoutLimit) {
  MakePrimary(3000);
  AddAsset("ad", 1000);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit =
                                penumbra::TimeDelta::FromMilliseconds(400)})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(1000)}})
          .ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 3300));
  EXPECT_EQ(splicer_->Breaks()[0].presentation_end,
            MediaTime::FromMilliseconds(1400));
}

TEST_F(SplicerTest, PlaysAnAssetListInOrderAndSkipsFailedAssets) {
  MakePrimary(2000);
  AddAsset("one", 300);
  AddAsset("broken", 300);
  AddAsset("two", 200);
  failing_.insert("broken");
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "one",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(300)},
                          {.uri = "broken",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(300)},
                          {.uri = "two",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(200)}})
          .ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 2400));
  EXPECT_THAT(requested_assets_, ElementsAre("one", "broken", "two"));
  int failed = 0;
  for (const SpliceEvent& event : events_) {
    if (event.type == SpliceEventType::kAssetFailed) {
      ++failed;
      EXPECT_EQ(event.uri, "broken");
    }
  }
  EXPECT_EQ(failed, 1);
  EXPECT_EQ(splicer_->Breaks()[0].presentation_end,
            MediaTime::FromMilliseconds(1500));
}

TEST_F(SplicerTest, AFailedOnlyAssetLeavesTheTimelineUntouched) {
  MakePrimary(2000);
  AddAsset("broken", 300);
  failing_.insert("broken");
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_->Resolve("b", {{.uri = "broken", .declared_duration = {}}})
          .ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 1900));
  EXPECT_EQ(recorder_->ended.size(), 2U);
}

TEST_F(SplicerTest, MissingAssetSourceFailsTheAsset) {
  MakePrimary(1500);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_->Resolve("b", {{.uri = "unknown", .declared_duration = {}}})
          .ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 1400));
}

TEST_F(SplicerTest, PreloadsOnlyTheNextAssetUntilItStarts) {
  MakePrimary(2000);
  AddAsset("one", 300);
  AddAsset("two", 300);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(splicer_
                  ->Resolve("b", {{.uri = "one", .declared_duration = {}},
                                  {.uri = "two", .declared_duration = {}}})
                  .ok());
  EXPECT_THAT(requested_assets_, ElementsAre("one"));
  Settle();
  EXPECT_TRUE(assets_["one"]->requests.size() >= 2U);
  Run(2);
  EXPECT_THAT(requested_assets_, ElementsAre("one"));
  Run();
  EXPECT_THAT(requested_assets_, ElementsAre("one", "two"));
}

TEST_F(SplicerTest, TrimsTheAudioSampleThatStraddlesTheCut) {
  MakePrimary(3000, 150);
  AddAsset("ad", 600, 150);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit =
                                penumbra::TimeDelta::FromMilliseconds(400)})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(400)}})
          .ok());
  Run();
  const auto& audio = recorder_->by_track.at(kAudio);
  const auto straddling =
      std::ranges::find_if(audio, [](const penumbra::EncodedSample& sample) {
        return sample.pts.value == 900;
      });
  ASSERT_NE(straddling, audio.end());
  EXPECT_TRUE(straddling->trim_end.is_known());
  EXPECT_EQ(straddling->trim_end.value, 50);
  const auto last_ad =
      std::ranges::find_if(audio, [](const penumbra::EncodedSample& sample) {
        return sample.pts.value == 1300;
      });
  ASSERT_NE(last_ad, audio.end());
  EXPECT_EQ(last_ad->trim_end.value, 50);
}

TEST_F(SplicerTest, ReplaysABreakWhenSeekingIntoItsRange) {
  MakePrimary(3000);
  AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(500)}})
          .ok());
  Run();
  ASSERT_EQ(recorder_->Times(kVideo), Range(0, 3400));
  const SeekPoint point =
      splicer_->ResolveSeek(MediaTime::FromMilliseconds(1200),
                            SeekMode::kAccurate, FastSeekSnap::kPrevious);
  EXPECT_EQ(point.presentation_time, MediaTime::FromMilliseconds(1000));
  EXPECT_EQ(point.decode_time, MediaTime::FromMilliseconds(1000));
  recorder_->Clear();
  recorder_->expected_ticket = 2;
  completed_.clear();
  assets_["ad"]->opened = false;
  assets_["ad"]->cursor_ms.clear();
  splicer_->Seek(2, point.decode_time);
  for (int round = 0; round < 60; ++round) {
    Settle();
    for (const std::uint32_t track : {kVideo, kAudio}) {
      if (!recorder_->ended.contains(track)) {
        splicer_->RequestSamples(2, track, 3);
      }
    }
  }
  EXPECT_EQ(recorder_->Times(kVideo), Range(1000, 3400));
  EXPECT_TRUE(recorder_->by_track.at(kVideo).front().discontinuity ||
              recorder_->by_track.at(kVideo).front().config_change != nullptr);
}

TEST_F(SplicerTest, MapsSeeksPastABreakThroughItsShift) {
  MakePrimary(3000);
  AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(500)}})
          .ok());
  const SeekPoint before =
      splicer_->ResolveSeek(MediaTime::FromMilliseconds(600),
                            SeekMode::kAccurate, FastSeekSnap::kPrevious);
  EXPECT_EQ(before.presentation_time, MediaTime::FromMilliseconds(600));
  const SeekPoint after =
      splicer_->ResolveSeek(MediaTime::FromMilliseconds(2000),
                            SeekMode::kAccurate, FastSeekSnap::kPrevious);
  EXPECT_EQ(after.presentation_time, MediaTime::FromMilliseconds(2000));
  recorder_->expected_ticket = 2;
  splicer_->Seek(2, after.decode_time);
  EXPECT_EQ(primary_->seeks.back(), MediaTime::FromMilliseconds(1500));
  for (int round = 0; round < 40; ++round) {
    Settle();
    for (const std::uint32_t track : {kVideo, kAudio}) {
      if (!recorder_->ended.contains(track)) {
        splicer_->RequestSamples(2, track, 3);
      }
    }
  }
  EXPECT_EQ(recorder_->Times(kVideo).front(), 2000);
  EXPECT_EQ(recorder_->Times(kVideo).back(), 3400);
  EXPECT_TRUE(requested_assets_.empty() ||
              splicer_->Breaks()[0].stage == SpliceStage::kDone);
}

TEST_F(SplicerTest, PlaysAPreRollAndAPostRoll) {
  MakePrimary(1000);
  AddAsset("pre", 300);
  AddAsset("post", 200);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "pre",
                            .start = MediaTime::Zero(),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "post",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_->Resolve("pre", {{.uri = "pre", .declared_duration = {}}}).ok());
  ASSERT_TRUE(
      splicer_->Resolve("post", {{.uri = "post", .declared_duration = {}}})
          .ok());
  Run();
  EXPECT_EQ(recorder_->Times(kVideo), Range(0, 1499));
  EXPECT_EQ(recorder_->ended.size(), 2U);
  EXPECT_EQ(recorder_->durations.back(), MediaTime::FromMilliseconds(1500));
}

TEST_F(SplicerTest, ValidatesBreaks) {
  MakePrimary(2000);
  Build();
  EXPECT_EQ(splicer_
                ->Expect({.id = "",
                          .start = MediaTime::Zero(),
                          .resume_offset = penumbra::TimeDelta::Zero(),
                          .playout_limit = penumbra::TimeDelta::Unknown()})
                .code(),
            absl::StatusCode::kInvalidArgument);
  ASSERT_TRUE(
      splicer_
          ->Expect({.id = "a",
                    .start = MediaTime::FromMilliseconds(500),
                    .resume_offset = penumbra::TimeDelta::FromMilliseconds(500),
                    .playout_limit = penumbra::TimeDelta::Unknown()})
          .ok());
  EXPECT_EQ(splicer_
                ->Expect({.id = "a",
                          .start = MediaTime::FromMilliseconds(1500),
                          .resume_offset = penumbra::TimeDelta::Zero(),
                          .playout_limit = penumbra::TimeDelta::Unknown()})
                .code(),
            absl::StatusCode::kAlreadyExists);
  EXPECT_EQ(splicer_
                ->Expect({.id = "overlap",
                          .start = MediaTime::FromMilliseconds(800),
                          .resume_offset = penumbra::TimeDelta::Zero(),
                          .playout_limit = penumbra::TimeDelta::Unknown()})
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(splicer_
                ->Resolve("missing", {{.uri = "x",
                                       .declared_duration =
                                           penumbra::TimeDelta::Unknown()}})
                .code(),
            absl::StatusCode::kNotFound);
  EXPECT_EQ(splicer_->Resolve("a", {}).code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(splicer_->Cancel("missing").code(), absl::StatusCode::kNotFound);
}

TEST_F(SplicerTest, RefusesBreaksTheStreamHasAlreadyPassed) {
  MakePrimary(2000);
  Build();
  Run(5);
  EXPECT_EQ(splicer_
                ->Expect({.id = "late",
                          .start = MediaTime::FromMilliseconds(100),
                          .resume_offset = penumbra::TimeDelta::Zero(),
                          .playout_limit = penumbra::TimeDelta::Unknown()})
                .code(),
            absl::StatusCode::kFailedPrecondition);
}

TEST_F(SplicerTest, SelectsTheCarriedAudioLanguageInTheAsset) {
  MakePrimary(2000);
  const auto ad = AddAsset("ad", 300);
  ad->description.audio_tracks = {Track("en", "en", true),
                                  Track("es", "es", false)};
  Build();
  splicer_->SetLanguages("es", "");
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_->Resolve("b", {{.uri = "ad", .declared_duration = {}}}).ok());
  Run();
  EXPECT_THAT(ad->audio_selections, ElementsAre("es"));
}

TEST_F(SplicerTest, AlignsAudioAndVideoAtBothEdgesOfTheBreak) {
  MakePrimary(3000);
  AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_->Resolve("b", {{.uri = "ad", .declared_duration = {}}}).ok());
  Run();
  const auto& video = recorder_->by_track.at(kVideo);
  const auto& audio = recorder_->by_track.at(kAudio);
  ASSERT_EQ(video.size(), audio.size());
  for (std::size_t index = 0; index < video.size(); ++index) {
    EXPECT_EQ(video[index].pts.value, audio[index].pts.value) << index;
    EXPECT_EQ(video[index].discontinuity, audio[index].discontinuity) << index;
  }
}

TEST_F(SplicerTest, ClosesTheAssetSourcesWhenTheBreakIsBehindTheStream) {
  MakePrimary(3000);
  const auto ad = AddAsset("ad", 300);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_->Resolve("b", {{.uri = "ad", .declared_duration = {}}}).ok());
  Run();
  EXPECT_TRUE(ad->closed);
}

TEST_F(SplicerTest, ForwardsTrackSelectionToThePrimary) {
  MakePrimary(1000);
  primary_->description.audio_tracks = {Track("a1", "en", true),
                                        Track("a2", "fr", false)};
  Build();
  EXPECT_TRUE(splicer_->SelectAudioTrack("a2"));
  EXPECT_FALSE(splicer_->SelectAudioTrack("missing"));
  EXPECT_THAT(primary_->audio_selections, ElementsAre("a2"));
}

TEST_F(SplicerTest, SkipsABreakTheSeekJumpsOver) {
  MakePrimary(3000);
  AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  const SeekPoint point =
      splicer_->ResolveSeek(MediaTime::FromMilliseconds(2000),
                            SeekMode::kAccurate, FastSeekSnap::kPrevious);
  EXPECT_EQ(point.presentation_time, MediaTime::FromMilliseconds(2000));
  recorder_->expected_ticket = 2;
  splicer_->Seek(2, point.decode_time);
  for (int round = 0; round < 40; ++round) {
    for (const std::uint32_t track : {kVideo, kAudio}) {
      if (!recorder_->ended.contains(track)) {
        splicer_->RequestSamples(2, track, 3);
      }
    }
  }
  EXPECT_EQ(recorder_->Times(kVideo), Range(2000, 2900));
  EXPECT_EQ(splicer_->Breaks()[0].stage, SpliceStage::kCancelled);
  EXPECT_EQ(
      splicer_->Resolve("b", {{.uri = "ad", .declared_duration = {}}}).code(),
      absl::StatusCode::kFailedPrecondition);
}

TEST_F(SplicerTest, ClampsFastSeeksAfterABreakToItsResumePoint) {
  MakePrimary(5000, 100, 1000);
  AddAsset("ad", 500);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1500),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(500)}})
          .ok());
  ASSERT_EQ(splicer_->Breaks()[0].presentation_end,
            MediaTime::FromMilliseconds(2000));
  const SeekPoint fast =
      splicer_->ResolveSeek(MediaTime::FromMilliseconds(2100), SeekMode::kFast,
                            FastSeekSnap::kPrevious);
  EXPECT_EQ(fast.presentation_time, MediaTime::FromMilliseconds(2000));
  EXPECT_EQ(fast.decode_time, MediaTime::FromMilliseconds(1500));
  const SeekPoint earlier =
      splicer_->ResolveSeek(MediaTime::FromMilliseconds(1200), SeekMode::kFast,
                            FastSeekSnap::kPrevious);
  EXPECT_EQ(earlier.presentation_time, MediaTime::FromMilliseconds(1000));
  EXPECT_EQ(earlier.decode_time, MediaTime::FromMilliseconds(1000));
}

TEST_F(SplicerTest, EndsTheAssetWhereItsSourceFailedMidPlay) {
  MakePrimary(3000);
  const auto ad = AddAsset("ad", 1000);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(1000)}})
          .ok());
  ad->Hold();
  Run(10);
  const std::size_t before = recorder_->Times(kVideo).size();
  ASSERT_GE(before, 10U);
  ad->sink->OnSourceError(Failure());
  Run();
  const std::vector<std::int64_t> times = recorder_->Times(kVideo);
  ASSERT_GT(times.size(), before);
  for (std::size_t index = 1; index < times.size(); ++index) {
    EXPECT_EQ(times[index], times[index - 1] + 100) << index;
  }
  EXPECT_EQ(recorder_->ended.size(), 2U);
}

TEST_F(SplicerTest, KeepsPlayingAnAssetThatReportsADegradedSource) {
  MakePrimary(3000);
  const auto ad = AddAsset("ad", 1000);
  Build();
  ASSERT_TRUE(splicer_
                  ->Expect({.id = "b",
                            .start = MediaTime::FromMilliseconds(1000),
                            .resume_offset = penumbra::TimeDelta::Zero(),
                            .playout_limit = penumbra::TimeDelta::Unknown()})
                  .ok());
  ASSERT_TRUE(
      splicer_
          ->Resolve("b", {{.uri = "ad",
                           .declared_duration =
                               penumbra::TimeDelta::FromMilliseconds(1000)}})
          .ok());
  ad->Hold();
  Run(10);
  base::ErrorDetail warning = Failure();
  warning.severity = base::ErrorSeverity::kDegraded;
  ad->sink->OnSourceError(warning);
  ad->Release();
  Run();
  EXPECT_EQ(recorder_->errors, 1);
  EXPECT_THAT(EventTypes(),
              testing::Not(testing::Contains(SpliceEventType::kAssetFailed)));
  EXPECT_EQ(recorder_->ended.size(), 2U);
}
}
}
