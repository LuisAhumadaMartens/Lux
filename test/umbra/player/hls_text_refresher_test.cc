#include "umbra/player/hls_text_refresher.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/media_time.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/manifest/segment.h"
#include "umbra/pipeline/adaptive_source.h"
#include "umbra/player/source_router.h"
#include "umbra/player/text_track.h"
#include "umbra/player/text_track_routing.h"

namespace umbra::player::internal {
namespace {

constexpr const char* kPlaylist = "https://media.test/subs.m3u8";
constexpr const char* kPlain =
    "WEBVTT\n\n00:00:00.500 --> 00:00:01.500\nplain\n";
constexpr const char* kMapped =
    "WEBVTT\nX-TIMESTAMP-MAP=MPEGTS:900000,LOCAL:00:00:00.000\n\n"
    "00:00:00.500 --> 00:00:01.500\nmapped\n";

std::string Segment(int sequence) {
  return "https://media.test/" + std::to_string(sequence) + ".vtt";
}

std::string Playlist(int first, int count, bool ended = false) {
  std::string playlist = "#EXTM3U\n#EXT-X-TARGETDURATION:4\n";
  playlist += "#EXT-X-MEDIA-SEQUENCE:" + std::to_string(first) + "\n";
  for (int sequence = first; sequence < first + count; ++sequence) {
    playlist += "#EXTINF:4,\n" + std::to_string(sequence) + ".vtt\n";
  }
  return ended ? playlist + "#EXT-X-ENDLIST\n" : playlist;
}

class HlsTextRefresherTest : public ::testing::Test {
 protected:
  HlsTextRefresherTest()
      : runner_(environment_.CreateSequencedTaskRunner(
            base::TaskPriority::kControl)),
        track_(std::make_shared<TextTrack>(TextTrackKind::kSubtitles, "English",
                                           "en", std::size_t{1024} * 1024)) {
    track_->set_mode(TextTrackMode::kShowing);
    for (int sequence = 0; sequence < 16; ++sequence) {
      responses_[Segment(sequence)] = kPlain;
    }
  }

  void Start() {
    refresher_ = std::make_shared<HlsTextRefresher>(HlsTextRefresherConfig{
        .playlist_url = kPlaylist,
        .track = track_,
        .runner = runner_,
        .load =
            [this](const std::string& url, std::size_t,
                   const TextPayloadCallback& callback) {
              requests_.push_back(url);
              if (defer_segments_ && url != kPlaylist) {
                pending_segments_.push_back(callback);
                return;
              }
              const auto found = responses_.find(url);
              if (found == responses_.end()) {
                callback(absl::UnavailableError("unavailable"));
                return;
              }
              callback(found->second);
            },
        .max_payload_bytes = 4096,
        .place =
            [this](const manifest::Segment& segment) {
              pipeline::HlsTextPlacement placement;
              if (placeable_) {
                placement.start = segment.start;
              }
              placement.container_offset = offset_;
              return placement;
            },
        .live = [this] { return live_; },
        .deliver =
            [this](const std::string&, TextSegmentTiming timing) {
              delivered_.push_back(timing);
            }});
    ASSERT_TRUE(runner_->PostTask(
        [this] { refresher_->Start(std::optional<std::string>()); }));
    environment_.RunUntilIdle();
  }

  void Advance(absl::Duration delta) { environment_.FastForwardBy(delta); }

  void CompleteNextSegment() {
    ASSERT_FALSE(pending_segments_.empty());
    auto complete = std::move(pending_segments_.front());
    pending_segments_.pop_front();
    ASSERT_TRUE(runner_->PostTask(
        [complete = std::move(complete)] { complete(std::string(kPlain)); }));
    environment_.RunUntilIdle();
  }

  [[nodiscard]] std::size_t Requests(const std::string& url) const {
    return static_cast<std::size_t>(std::ranges::count(requests_, url));
  }

  base::TestTaskEnvironment environment_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<TextTrack> track_;
  std::shared_ptr<HlsTextRefresher> refresher_;
  std::map<std::string, std::string> responses_;
  std::vector<std::string> requests_;
  std::deque<TextPayloadCallback> pending_segments_;
  std::vector<TextSegmentTiming> delivered_;
  std::optional<penumbra::TimeDelta> offset_ = penumbra::TimeDelta::Zero();
  bool placeable_ = true;
  bool live_ = true;
  bool defer_segments_ = false;
};

TEST_F(HlsTextRefresherTest, DoesNotQueueTheWholeOnDemandPlaylist) {
  constexpr int kSegments = 60;
  defer_segments_ = true;
  responses_[kPlaylist] = Playlist(0, kSegments, true);
  Start();
  for (int index = 0; index < kSegments; ++index) {
    ASSERT_EQ(pending_segments_.size(), 1U);
    EXPECT_EQ(requests_.back(), Segment(index));
    CompleteNextSegment();
  }
  EXPECT_TRUE(pending_segments_.empty());
  EXPECT_EQ(delivered_.size(), static_cast<std::size_t>(kSegments));
}

TEST_F(HlsTextRefresherTest, LetsAnInFlightSegmentFinishWhileLoadingIsHeld) {
  defer_segments_ = true;
  responses_[kPlaylist] = Playlist(0, 2, true);
  Start();
  ASSERT_EQ(Requests(Segment(0)), 1U);
  ASSERT_TRUE(
      runner_->PostTask([this] { refresher_->SetMediaLoading(false); }));
  CompleteNextSegment();

  EXPECT_EQ(delivered_.size(), 1U);
  EXPECT_EQ(Requests(Segment(1)), 0U);
  ASSERT_TRUE(runner_->PostTask([this] { refresher_->SetMediaLoading(true); }));
  environment_.RunUntilIdle();
  EXPECT_EQ(Requests(Segment(1)), 1U);
}

TEST_F(HlsTextRefresherTest, RestartsTheQueueAfterTheMediaSequenceResets) {
  defer_segments_ = true;
  responses_[kPlaylist] = Playlist(2, 2);
  Start();
  ASSERT_EQ(requests_.back(), Segment(2));

  responses_[kPlaylist] = Playlist(0, 2);
  Advance(absl::Seconds(4));
  ASSERT_EQ(pending_segments_.size(), 1U);
  CompleteNextSegment();
  EXPECT_TRUE(delivered_.empty());
  EXPECT_EQ(Requests(Segment(3)), 0U);
  EXPECT_EQ(requests_.back(), Segment(0));
  CompleteNextSegment();
  EXPECT_EQ(requests_.back(), Segment(1));
  CompleteNextSegment();
  EXPECT_EQ(delivered_.size(), 2U);
}

TEST_F(HlsTextRefresherTest, ReloadsAtTheTargetDurationAndSoonerWhenStale) {
  responses_[kPlaylist] = Playlist(0, 2);
  Start();
  ASSERT_EQ(Requests(kPlaylist), 1U);
  Advance(absl::Milliseconds(3900));
  EXPECT_EQ(Requests(kPlaylist), 1U);
  Advance(absl::Milliseconds(100));
  EXPECT_EQ(Requests(kPlaylist), 2U);
  Advance(absl::Milliseconds(1900));
  EXPECT_EQ(Requests(kPlaylist), 2U);
  Advance(absl::Milliseconds(100));
  EXPECT_EQ(Requests(kPlaylist), 3U);
}

TEST_F(HlsTextRefresherTest, LoadsOnlyNewSegmentsAsTheWindowSlides) {
  responses_[kPlaylist] = Playlist(0, 3);
  Start();
  responses_[kPlaylist] = Playlist(2, 3);
  Advance(absl::Seconds(4));
  for (int sequence = 0; sequence < 5; ++sequence) {
    EXPECT_EQ(Requests(Segment(sequence)), 1U) << sequence;
  }
  EXPECT_EQ(delivered_.size(), 5U);
}

TEST_F(HlsTextRefresherTest, LoadsAgainAfterTheMediaSequenceRestarts) {
  responses_[kPlaylist] = Playlist(8, 2);
  Start();
  responses_[kPlaylist] = Playlist(0, 2);
  Advance(absl::Seconds(4));
  EXPECT_EQ(Requests(Segment(0)), 1U);
  EXPECT_EQ(Requests(Segment(1)), 1U);
}

TEST_F(HlsTextRefresherTest, StopsReloadingAtTheEndList) {
  responses_[kPlaylist] = Playlist(0, 1);
  Start();
  responses_[kPlaylist] = Playlist(0, 2, true);
  Advance(absl::Seconds(4));
  EXPECT_EQ(Requests(Segment(1)), 1U);
  Advance(absl::Minutes(1));
  EXPECT_EQ(Requests(kPlaylist), 2U);
}

TEST_F(HlsTextRefresherTest, StopsReloadingWhileTheTrackIsDisabled) {
  responses_[kPlaylist] = Playlist(0, 1);
  Start();
  ASSERT_TRUE(runner_->PostTask(
      [this] { track_->set_mode(TextTrackMode::kDisabled); }));
  Advance(absl::Minutes(1));
  EXPECT_EQ(Requests(kPlaylist), 1U);
  responses_[kPlaylist] = Playlist(14, 2);
  ASSERT_TRUE(
      runner_->PostTask([this] { track_->set_mode(TextTrackMode::kHidden); }));
  environment_.RunUntilIdle();
  EXPECT_EQ(Requests(kPlaylist), 2U);
  EXPECT_EQ(Requests(Segment(14)), 1U);
  EXPECT_EQ(Requests(Segment(15)), 1U);
  Advance(absl::Seconds(4));
  EXPECT_EQ(Requests(kPlaylist), 3U);
}

TEST_F(HlsTextRefresherTest, LoadsADisabledTrackOnce) {
  track_->set_mode(TextTrackMode::kDisabled);
  responses_[kPlaylist] = Playlist(0, 1);
  Start();
  Advance(absl::Minutes(1));
  EXPECT_EQ(Requests(kPlaylist), 1U);
  EXPECT_EQ(Requests(Segment(0)), 1U);
}

TEST_F(HlsTextRefresherTest, BacksOffWhileALivePlaylistFails) {
  responses_[kPlaylist] = Playlist(0, 1);
  Start();
  responses_.erase(kPlaylist);
  Advance(absl::Seconds(4));
  ASSERT_EQ(Requests(kPlaylist), 2U);
  std::size_t expected = 2;
  for (const int seconds : {1, 2, 4, 8, 16, 30, 30}) {
    Advance(absl::Seconds(seconds) - absl::Milliseconds(100));
    EXPECT_EQ(Requests(kPlaylist), expected) << seconds;
    Advance(absl::Milliseconds(100));
    EXPECT_EQ(Requests(kPlaylist), ++expected) << seconds;
  }
  responses_[kPlaylist] = Playlist(0, 2);
  Advance(absl::Seconds(30));
  EXPECT_EQ(Requests(Segment(1)), 1U);
}

TEST_F(HlsTextRefresherTest, TreatsAnUnreadablePlaylistAsAFailedReload) {
  responses_[kPlaylist] = Playlist(0, 1);
  Start();
  responses_[kPlaylist] = "not a playlist";
  Advance(absl::Seconds(4));
  responses_[kPlaylist] = Playlist(0, 2);
  Advance(absl::Seconds(1));
  EXPECT_EQ(Requests(Segment(1)), 1U);
}

TEST_F(HlsTextRefresherTest, DoesNotRetryAFailedOnDemandPlaylist) {
  live_ = false;
  Start();
  Advance(absl::Minutes(1));
  EXPECT_EQ(Requests(kPlaylist), 1U);
}

TEST_F(HlsTextRefresherTest, RetriesAFirstFailureOfALiveStream) {
  Start();
  responses_[kPlaylist] = Playlist(0, 1);
  Advance(absl::Seconds(1));
  EXPECT_EQ(Requests(Segment(0)), 1U);
}

TEST_F(HlsTextRefresherTest, RetriesAFailedSegmentOnTheNextReload) {
  responses_[kPlaylist] = Playlist(0, 1);
  responses_.erase(Segment(0));
  Start();
  EXPECT_TRUE(delivered_.empty());
  responses_[Segment(0)] = kPlain;
  Advance(absl::Seconds(4));
  EXPECT_EQ(Requests(Segment(0)), 2U);
  EXPECT_EQ(delivered_.size(), 1U);
}

TEST_F(HlsTextRefresherTest, DoesNotRefetchAFailedSegmentWhileCuesWait) {
  offset_.reset();
  responses_[kPlaylist] = Playlist(0, 2, true);
  responses_.erase(Segment(0));
  responses_[Segment(1)] = kMapped;
  Start();
  Advance(absl::Seconds(2));
  EXPECT_EQ(Requests(Segment(0)), 1U);
}

TEST_F(HlsTextRefresherTest, WaitsUntilALiveSegmentCanBePlaced) {
  placeable_ = false;
  responses_[kPlaylist] = Playlist(0, 1);
  Start();
  Advance(absl::Seconds(1));
  EXPECT_EQ(Requests(Segment(0)), 0U);
  placeable_ = true;
  Advance(absl::Milliseconds(250));
  EXPECT_EQ(Requests(Segment(0)), 1U);
  EXPECT_EQ(delivered_.size(), 1U);
}

TEST_F(HlsTextRefresherTest, HoldsOnlyMappedCuesUntilTheClockOffsetIsKnown) {
  offset_.reset();
  responses_[kPlaylist] = Playlist(0, 2, true);
  responses_[Segment(1)] = kMapped;
  Start();
  ASSERT_EQ(delivered_.size(), 1U);
  EXPECT_EQ(delivered_.front().start_seconds, 0.0);
  offset_ = penumbra::TimeDelta::FromSeconds(-10);
  Advance(absl::Milliseconds(250));
  ASSERT_EQ(delivered_.size(), 2U);
  EXPECT_EQ(delivered_.back().start_seconds, 4.0);
  EXPECT_EQ(delivered_.back().container_offset_seconds, -10.0);
  EXPECT_EQ(Requests(Segment(1)), 1U);
}

TEST_F(HlsTextRefresherTest, DoesNothingAfterStop) {
  responses_[kPlaylist] = Playlist(0, 1);
  Start();
  ASSERT_TRUE(runner_->PostTask([this] { refresher_->Stop(); }));
  Advance(absl::Minutes(1));
  EXPECT_EQ(Requests(kPlaylist), 1U);
}

}
}
