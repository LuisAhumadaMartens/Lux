#include "umbra/manifest/hls_live.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/stream_info.h"
#include "test_util.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/status.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/manifest/hls_low_latency.h"
#include "umbra/manifest/ids.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/segment.h"
#include "umbra/manifest/segment_index.h"

namespace umbra::manifest {
namespace {

using test_data::Delta;
using test_data::MakeAudioTrack;
using test_data::MakeExplicitIndex;
using test_data::MakePeriod;
using test_data::MakeVideoTrack;

class ManualHandle final : public penumbra::HttpRequestHandle {
 public:
  explicit ManualHandle(std::shared_ptr<bool> cancelled)
      : cancelled_(std::move(cancelled)) {}

  void Cancel() override { *cancelled_ = true; }
  absl::Status Pause() override { return absl::OkStatus(); }
  absl::Status Resume() override { return absl::OkStatus(); }

 private:
  std::shared_ptr<bool> cancelled_;
};

class ManualTransport final : public penumbra::HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override {
    requests.push_back(std::move(request));
    callbacks_.push_back(std::move(callbacks));
    auto cancelled = std::make_shared<bool>(false);
    cancellations.push_back(cancelled);
    return std::unique_ptr<penumbra::HttpRequestHandle>(
        std::make_unique<ManualHandle>(std::move(cancelled)));
  }

  absl::Status Stop() override { return absl::OkStatus(); }

  void Complete(std::size_t request_index, std::string body,
                std::string final_url) {
    const auto& callbacks = callbacks_.at(request_index);
    penumbra::HttpResponseHead head;
    head.status = 200;
    head.final_url = final_url;
    head.protocol = protocol;
    static_cast<void>(callbacks->OnResponse(std::move(head)));
    std::vector<std::uint8_t> bytes(body.begin(), body.end());
    static_cast<void>(callbacks->OnChunk(
        {.data = penumbra::SharedBytes::Adopt(std::move(bytes)),
         .arrival_time = absl::ZeroDuration()}));
    penumbra::HttpMetrics metrics;
    metrics.status = 200;
    metrics.final_url = std::move(final_url);
    static_cast<void>(callbacks->OnComplete(std::move(metrics)));
  }

  void Error(std::size_t request_index, absl::Status status) {
    static_cast<void>(callbacks_.at(request_index)->OnError(std::move(status)));
  }

  void Reject(std::size_t request_index, int status) {
    penumbra::HttpResponseHead head;
    head.status = status;
    head.final_url = requests.at(request_index).url;
    static_cast<void>(
        callbacks_.at(request_index)->OnResponse(std::move(head)));
  }

  std::vector<penumbra::HttpRequest> requests;
  std::vector<std::shared_ptr<bool>> cancellations;
  penumbra::HttpProtocol protocol = penumbra::HttpProtocol::kUnknown;

 private:
  std::vector<std::shared_ptr<penumbra::HttpTransportCallbacks>> callbacks_;
};

class MaximumSequenceIndex final : public SegmentIndex {
 public:
  explicit MaximumSequenceIndex(Segment segment)
      : SegmentIndex(1, std::numeric_limits<std::int64_t>::max(), {}, {}),
        segment_(std::move(segment)) {}

  [[nodiscard]] Kind IndexKind() const override { return Kind::kExplicit; }
  [[nodiscard]] Segment At(std::size_t position) const override {
    static_cast<void>(position);
    return segment_;
  }
  [[nodiscard]] penumbra::MediaTime StartOf(
      std::size_t position) const override {
    static_cast<void>(position);
    return segment_.start;
  }
  [[nodiscard]] penumbra::MediaTime EndOf(std::size_t position) const override {
    static_cast<void>(position);
    return segment_.End();
  }
  [[nodiscard]] bool Equals(const SegmentIndex& other) const override {
    return this == &other;
  }
  [[nodiscard]] std::size_t ApproximateBytes() const override {
    return sizeof(*this) + segment_.uri.size();
  }

 private:
  Segment segment_;
};

std::string LivePlaylist(std::int64_t first_sequence,
                         std::string first_segment = "segment1.ts");

class SynchronousTransport final : public penumbra::HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override {
    requests.push_back(std::move(request));
    const std::string body = LivePlaylist(0);
    penumbra::HttpResponseHead head;
    head.status = 200;
    head.final_url = requests.back().url;
    static_cast<void>(callbacks->OnResponse(std::move(head)));
    static_cast<void>(callbacks->OnChunk(
        {.data = penumbra::SharedBytes::Adopt(
             std::vector<std::uint8_t>(body.begin(), body.end())),
         .arrival_time = absl::ZeroDuration()}));
    penumbra::HttpMetrics metrics;
    metrics.status = 200;
    metrics.final_url = requests.back().url;
    static_cast<void>(callbacks->OnComplete(std::move(metrics)));
    auto cancelled = std::make_shared<bool>(false);
    cancellations.push_back(cancelled);
    return std::unique_ptr<penumbra::HttpRequestHandle>(
        std::make_unique<ManualHandle>(std::move(cancelled)));
  }

  absl::Status Stop() override { return absl::OkStatus(); }

  std::vector<penumbra::HttpRequest> requests;
  std::vector<std::shared_ptr<bool>> cancellations;
};

std::shared_ptr<const Presentation> LivePresentation(bool resolved = false) {
  Presentation presentation;
  presentation.protocol = Protocol::kHls;
  presentation.type = PresentationType::kDynamic;
  presentation.duration = Delta(8);
  LiveInfo live;
  live.window_start = test_data::Seconds(0);
  live.window_end = test_data::Seconds(8);
  live.target_segment_duration = Delta(4);
  presentation.live = live;
  Track track = MakeVideoTrack("v1", 2'000'000, 720,
                               resolved ? MakeExplicitIndex(0, 2) : nullptr);
  if (!resolved) {
    IndexLocation location;
    location.uri = "https://cdn.example/live.m3u8";
    track.segments = SegmentIndexProvider::Deferred(std::move(location));
  }
  presentation.periods.push_back(
      MakePeriod("p0", 0, 8,
                 {test_data::MakeSet("video", penumbra::StreamType::kVideo,
                                     {std::move(track)})}));
  return std::make_shared<const Presentation>(std::move(presentation));
}

std::shared_ptr<const Presentation> LivePresentationWithAudio() {
  Presentation presentation = *LivePresentation();
  Period period = *presentation.periods[0];
  Track audio = MakeAudioTrack("a1", 128'000, nullptr);
  IndexLocation location;
  location.uri = "https://cdn.example/audio.m3u8";
  audio.segments = SegmentIndexProvider::Deferred(std::move(location));
  period.switching_sets.push_back(test_data::MakeSet(
      "audio", penumbra::StreamType::kAudio, {std::move(audio)}));
  presentation.periods[0] = Freeze(std::move(period));
  return std::make_shared<const Presentation>(std::move(presentation));
}

std::string LivePlaylist(std::int64_t first_sequence,
                         std::string first_segment) {
  return "#EXTM3U\n"
         "#EXT-X-TARGETDURATION:4\n"
         "#EXT-X-MEDIA-SEQUENCE:" +
         std::to_string(first_sequence) + "\n#EXTINF:4,\n" +
         std::move(first_segment) + "\n#EXTINF:4,\nsegment2.ts\n";
}

std::string SlidingPlaylist(std::int64_t first_sequence,
                            std::int64_t segment_count) {
  std::string playlist =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:" +
      std::to_string(first_sequence) + "\n";
  for (std::int64_t offset = 0; offset < segment_count; ++offset) {
    const std::int64_t sequence = first_sequence + offset;
    playlist.append("#EXTINF:4,\nsegment");
    playlist.append(std::to_string(sequence));
    playlist.append(".ts\n");
  }
  return playlist;
}

std::string DiscontinuousWindow(std::int64_t first_sequence,
                                std::int64_t segment_count,
                                std::int64_t period_length) {
  std::string playlist =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:" +
      std::to_string(first_sequence) + "\n#EXT-X-DISCONTINUITY-SEQUENCE:" +
      std::to_string(first_sequence / period_length) + "\n";
  for (std::int64_t offset = 0; offset < segment_count; ++offset) {
    const std::int64_t sequence = first_sequence + offset;
    const std::int64_t period = sequence / period_length;
    const bool starts_period = sequence % period_length == 0 && sequence > 0;
    if (starts_period && offset > 0) {
      playlist.append("#EXT-X-DISCONTINUITY\n");
    }
    if (starts_period || offset == 0) {
      playlist.append("#EXT-X-MAP:URI=\"init");
      playlist.append(std::to_string(period));
      playlist.append(".mp4\"\n");
    }
    playlist.append("#EXTINF:4,\nsegment");
    playlist.append(std::to_string(sequence));
    playlist.append(".m4s\n");
  }
  return playlist;
}

HlsMediaPlaylistTarget VideoTarget(
    const std::shared_ptr<const Presentation>& presentation) {
  const auto* const track = presentation->periods[0]->FindTrack(TrackId("v1"));
  const std::string uri = track->segments.Location().has_value()
                              ? track->segments.Location()->uri
                              : "https://cdn.example/live.m3u8";
  return {.track = TrackId("v1"), .uri = uri, .video = true};
}

HlsMediaPlaylistTarget AudioTarget(
    const std::shared_ptr<const Presentation>& presentation) {
  const auto* const track = presentation->periods[0]->FindTrack(TrackId("a1"));
  const std::string uri = track->segments.Location().has_value()
                              ? track->segments.Location()->uri
                              : "https://cdn.example/audio.m3u8";
  return {.track = TrackId("a1"), .uri = uri, .video = false};
}

TEST(HlsMediaPlaylistRefresherTest, ParsesRedirectedPlaylistAndSchedulesNext) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentation();
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();
  ASSERT_EQ(transport->requests.size(), 1U);
  EXPECT_EQ(transport->requests[0].url, "https://cdn.example/live.m3u8");

  std::string event = LivePlaylist(1);
  event.insert(event.find('\n') + 1, "#EXT-X-PLAYLIST-TYPE:EVENT\n");
  transport->Complete(0, event, "https://edge.example/live.m3u8");
  environment.RunUntilIdle();

  ASSERT_EQ(updates.size(), 1U);
  ASSERT_TRUE(updates[0].status.ok()) << updates[0].status;
  EXPECT_TRUE(updates[0].initial);
  ASSERT_TRUE(updates[0].presentation->live.has_value());
  EXPECT_TRUE(updates[0].presentation->live->growing_window);
  const auto* const track =
      updates[0].presentation->periods[0]->FindTrack(TrackId("v1"));
  ASSERT_NE(track, nullptr);
  ASSERT_TRUE(track->segments.is_resolved());
  EXPECT_EQ(track->segments.Index()->FirstSequenceNumber(), 1);
  ASSERT_TRUE(track->segments.Location().has_value());
  EXPECT_EQ(track->segments.Location()->uri, "https://edge.example/live.m3u8");
  EXPECT_EQ(track->segments.Index()->At(0).uri,
            "https://edge.example/segment1.ts");
  EXPECT_EQ(environment.NextPendingTaskDelay(), absl::Seconds(4));

  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, RequestsCarryTheConfiguredConnectTimeout) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentation();
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .connect_timeout = absl::Milliseconds(2500),
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [](const HlsMediaPlaylistRefreshUpdate&) {}});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();
  ASSERT_EQ(transport->requests.size(), 1U);
  EXPECT_EQ(transport->requests[0].connect_timeout, absl::Milliseconds(2500));

  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, RejectsANonPositiveConnectTimeout) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentation();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = std::make_shared<ManualTransport>(),
       .runner = runner,
       .connect_timeout = absl::ZeroDuration(),
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [](const HlsMediaPlaylistRefreshUpdate&) {}});
  EXPECT_EQ(refresher.status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(HlsMediaPlaylistRefresherTest, RejectsChangedOverlappingSegmentUri) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentation(true);
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto target = VideoTarget(presentation);
  target.uri = "https://cdn.example/live.m3u8";
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {target},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();

  transport->Complete(0, LivePlaylist(1, "changed.ts"),
                      "https://cdn.example/live.m3u8");
  environment.RunUntilIdle();

  ASSERT_EQ(updates.size(), 1U);
  EXPECT_EQ(updates[0].status.code(), absl::StatusCode::kInvalidArgument);
  EXPECT_TRUE(updates[0]
                  .presentation->periods[0]
                  ->FindTrack(TrackId("v1"))
                  ->segments.Index()
                  ->Equals(*presentation->periods[0]
                                ->FindTrack(TrackId("v1"))
                                ->segments.Index()));
  environment.FastForwardBy(absl::Minutes(1));
  EXPECT_EQ(transport->requests.size(), 1U);
  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, HandlesMaximumLastSequenceWithoutOverflow) {
  base::TestTaskEnvironment environment;
  Presentation presentation = *LivePresentation(true);
  Period period = *presentation.periods[0];
  SwitchingSet switching_set = *period.switching_sets[0];
  Track track = *switching_set.tracks[0];
  Segment segment;
  segment.sequence_number = std::numeric_limits<std::int64_t>::max();
  segment.start = test_data::Seconds(0);
  segment.duration = Delta(4);
  segment.uri = "https://cdn.example/old.ts";
  segment.program_date_time = absl::FromUnixSeconds(1'704'067'200);
  track.segments = SegmentIndexProvider::Resolved(
      std::make_shared<const MaximumSequenceIndex>(std::move(segment)));
  switching_set.tracks[0] = Freeze(std::move(track));
  period.switching_sets[0] = Freeze(std::move(switching_set));
  presentation.periods[0] = Freeze(std::move(period));
  auto previous = std::make_shared<const Presentation>(std::move(presentation));

  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = previous,
       .targets = {VideoTarget(previous)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();
  ASSERT_EQ(transport->requests.size(), 1U);

  transport->Complete(
      0,
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
      "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00Z\n"
      "#EXTINF:4,\nnew.ts\n",
      "https://cdn.example/live.m3u8");
  environment.RunUntilIdle();

  ASSERT_EQ(updates.size(), 1U);
  EXPECT_EQ(updates[0].status.code(), absl::StatusCode::kInvalidArgument);
  (*refresher)->Stop();
}

TEST(HlsMediaPlaylistRefresherTest,
     ReportsTheCommonWindowForSelectedRenditions) {
  base::TestTaskEnvironment environment;
  Presentation presentation = *LivePresentationWithAudio();
  Period period = *presentation.periods[0];
  SwitchingSet video_set = *period.switching_sets[0];
  Track video = *video_set.tracks[0];
  ExplicitSegmentIndexParameters video_parameters;
  video_parameters.first_sequence_number = 0;
  for (std::int64_t sequence = 0; sequence < 2; ++sequence) {
    Segment segment;
    segment.sequence_number = sequence;
    segment.start = test_data::Seconds(sequence * 4);
    segment.duration = Delta(4);
    segment.uri =
        "https://cdn.example/segment" + std::to_string(sequence + 1) + ".ts";
    video_parameters.segments.push_back(std::move(segment));
  }
  auto video_index = ExplicitSegmentIndex::Create(std::move(video_parameters));
  ASSERT_TRUE(video_index.ok()) << video_index.status();
  video.segments = SegmentIndexProvider::Resolved(*video_index);
  video_set.tracks[0] = Freeze(std::move(video));
  period.switching_sets[0] = Freeze(std::move(video_set));

  SwitchingSet audio_set = *period.switching_sets[1];
  Track audio = *audio_set.tracks[0];
  audio.segments = SegmentIndexProvider::Resolved(MakeExplicitIndex(1, 2));
  audio_set.tracks[0] = Freeze(std::move(audio));
  period.switching_sets[1] = Freeze(std::move(audio_set));
  presentation.periods[0] = Freeze(std::move(period));
  auto previous = std::make_shared<const Presentation>(std::move(presentation));

  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = previous,
       .targets = {VideoTarget(previous), AudioTarget(previous)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();
  ASSERT_EQ(transport->requests.size(), 1U);

  transport->Complete(0, LivePlaylist(0), "https://cdn.example/live.m3u8");
  environment.RunUntilIdle();

  ASSERT_EQ(updates.size(), 1U);
  ASSERT_TRUE(updates[0].status.ok()) << updates[0].status;
  ASSERT_TRUE(updates[0].presentation->live.has_value());
  EXPECT_EQ(updates[0].presentation->live->window_start, test_data::Seconds(4));
  EXPECT_EQ(updates[0].presentation->live->window_end, test_data::Seconds(8));
  (*refresher)->Stop();
}

TEST(HlsMediaPlaylistRefresherTest, FetchesEachSelectedRenditionPlaylist) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentationWithAudio();
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation), AudioTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();
  ASSERT_EQ(transport->requests.size(), 1U);
  EXPECT_EQ(transport->requests[0].url, "https://cdn.example/live.m3u8");

  transport->Complete(0, LivePlaylist(0), "https://cdn.example/live.m3u8");
  environment.RunUntilIdle();

  ASSERT_EQ(updates.size(), 1U);
  ASSERT_TRUE(updates[0].status.ok()) << updates[0].status;
  ASSERT_EQ(transport->requests.size(), 2U);
  EXPECT_EQ(transport->requests[1].url, "https://cdn.example/audio.m3u8");
  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, AlignsTwoHundredSlidingRefreshes) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentation();
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();

  for (std::int64_t first_sequence = 0; first_sequence <= 200;
       ++first_sequence) {
    ASSERT_EQ(transport->requests.size(),
              static_cast<std::size_t>(first_sequence + 1));
    transport->Complete(static_cast<std::size_t>(first_sequence),
                        SlidingPlaylist(first_sequence, 3),
                        "https://cdn.example/live.m3u8");
    environment.RunUntilIdle();
    ASSERT_EQ(updates.size(), static_cast<std::size_t>(first_sequence + 1));
    ASSERT_TRUE(updates.back().status.ok()) << updates.back().status;
    const auto* const track =
        updates.back().presentation->periods[0]->FindTrack(TrackId("v1"));
    ASSERT_NE(track, nullptr);
    const SegmentIndex* index = track->segments.Index();
    ASSERT_NE(index, nullptr);
    ASSERT_EQ(index->FirstSequenceNumber(), first_sequence);
    EXPECT_EQ(index->Start(), test_data::Seconds(first_sequence * 4));
    EXPECT_EQ(index->At(0).uri, "https://cdn.example/segment" +
                                    std::to_string(first_sequence) + ".ts");
    if (first_sequence > 0) {
      EXPECT_EQ(index->At(0).start, updates[updates.size() - 2]
                                        .presentation->periods[0]
                                        ->FindTrack(TrackId("v1"))
                                        ->segments.Index()
                                        ->At(1)
                                        .start);
    }
    if (first_sequence < 200) {
      environment.FastForwardBy(absl::Seconds(4));
      environment.RunUntilIdle();
    }
  }
  (*refresher)->Stop();
  environment.RunUntilIdle();
}

struct RefresherRun {
  base::TestTaskEnvironment environment;
  std::shared_ptr<ManualTransport> transport =
      std::make_shared<ManualTransport>();
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  std::shared_ptr<const Presentation> presentation = LivePresentation();
  absl::StatusOr<std::unique_ptr<HlsMediaPlaylistRefresher>> refresher =
      absl::InternalError("not started");

  void Start() {
    auto runner =
        environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
    refresher = HlsMediaPlaylistRefresher::Create(
        {.presentation = presentation,
         .targets = {VideoTarget(presentation)},
         .transport = transport,
         .runner = runner,
         .cmcd = std::nullopt,
         .clock = &environment.clock(),
         .on_update = [this](HlsMediaPlaylistRefreshUpdate update) {
           updates.push_back(std::move(update));
         }});
    ASSERT_TRUE(refresher.ok()) << refresher.status();
    runner->PostTask([this] { (*refresher)->Start(); });
    environment.RunUntilIdle();
  }

  void Respond(std::size_t request, const std::string& body) {
    transport->Complete(request, body, "https://cdn.example/live.m3u8");
    environment.RunUntilIdle();
  }

  const SegmentIndex* LatestIndex() const {
    const auto* const track =
        updates.back().presentation->periods[0]->FindTrack(TrackId("v1"));
    return track == nullptr ? nullptr : track->segments.Index();
  }

  void Stop() {
    (*refresher)->Stop();
    environment.RunUntilIdle();
  }
};

TEST(HlsMediaPlaylistRefresherTest, AcceptsAPlaylistWithDiscontinuities) {
  RefresherRun run;
  run.Start();

  run.Respond(0, DiscontinuousWindow(0, 4, 2));

  ASSERT_EQ(run.updates.size(), 1U);
  ASSERT_TRUE(run.updates[0].status.ok()) << run.updates[0].status;
  const SegmentIndex* const index = run.LatestIndex();
  ASSERT_NE(index, nullptr);
  ASSERT_EQ(index->size(), 4U);
  EXPECT_EQ(index->At(0).discontinuity_sequence, 0);
  EXPECT_EQ(index->At(1).discontinuity_sequence, 0);
  EXPECT_EQ(index->At(2).discontinuity_sequence, 1);
  EXPECT_EQ(index->At(3).discontinuity_sequence, 1);
  ASSERT_EQ(index->InitSections().size(), 2U);
  EXPECT_EQ(index->InitSections()[0].uri, "https://cdn.example/init0.mp4");
  EXPECT_EQ(index->InitSections()[1].uri, "https://cdn.example/init1.mp4");
  EXPECT_NE(index->At(1).init_index, index->At(2).init_index);
  EXPECT_EQ(index->At(3).End(), test_data::Seconds(16));
  run.Stop();
}

TEST(HlsMediaPlaylistRefresherTest,
     KeepsDiscontinuitySequencesAcrossTwoHundredSlidingRefreshes) {
  constexpr std::int64_t kPeriodLength = 3;
  constexpr std::int64_t kWindow = 7;
  RefresherRun run;
  run.Start();

  for (std::int64_t first = 0; first <= 200; ++first) {
    ASSERT_EQ(run.transport->requests.size(),
              static_cast<std::size_t>(first + 1));
    run.Respond(static_cast<std::size_t>(first),
                DiscontinuousWindow(first, kWindow, kPeriodLength));
    ASSERT_EQ(run.updates.size(), static_cast<std::size_t>(first + 1));
    ASSERT_TRUE(run.updates.back().status.ok()) << run.updates.back().status;
    const SegmentIndex* const index = run.LatestIndex();
    ASSERT_NE(index, nullptr);
    ASSERT_EQ(index->size(), static_cast<std::size_t>(kWindow));
    for (std::size_t position = 0; position < index->size(); ++position) {
      const Segment segment = index->At(position);
      const std::int64_t sequence = first + static_cast<std::int64_t>(position);
      ASSERT_EQ(segment.sequence_number, sequence);
      EXPECT_EQ(segment.discontinuity_sequence, sequence / kPeriodLength);
      EXPECT_EQ(segment.start, test_data::Seconds(sequence * 4));
    }
    if (first < 200) {
      run.environment.FastForwardBy(absl::Seconds(4));
      run.environment.RunUntilIdle();
    }
  }
  run.Stop();
}

TEST(HlsMediaPlaylistRefresherTest,
     RejectsARefreshThatMovesASegmentToAnotherDiscontinuity) {
  RefresherRun run;
  run.Start();
  run.Respond(0, DiscontinuousWindow(0, 4, 2));
  ASSERT_EQ(run.updates.size(), 1U);
  ASSERT_TRUE(run.updates[0].status.ok()) << run.updates[0].status;

  run.environment.FastForwardBy(absl::Seconds(4));
  run.environment.RunUntilIdle();
  ASSERT_EQ(run.transport->requests.size(), 2U);
  run.Respond(1, DiscontinuousWindow(0, 4, 3));

  ASSERT_EQ(run.updates.size(), 2U);
  EXPECT_EQ(run.updates[1].status.code(), absl::StatusCode::kInvalidArgument);
  run.environment.FastForwardBy(absl::Minutes(1));
  EXPECT_EQ(run.transport->requests.size(), 2U);
  run.Stop();
}

TEST(HlsMediaPlaylistRefresherTest,
     SynchronousTransportCallbacksAreDeferredUntilStartReturns) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentationWithAudio();
  auto transport = std::make_shared<SynchronousTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation), AudioTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher, &updates] {
    (*refresher)->Start();
    EXPECT_TRUE(updates.empty());
  });
  environment.RunUntilIdle();

  ASSERT_EQ(transport->requests.size(), 2U);
  ASSERT_EQ(updates.size(), 2U);
  EXPECT_TRUE(updates[0].status.ok()) << updates[0].status;
  EXPECT_TRUE(updates[1].status.ok()) << updates[1].status;
  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, HonorsDisabledStalePlaylistFailover) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentation();
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .stale_playlist_failover = false,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();
  for (int refresh = 0; refresh < 3; ++refresh) {
    if (refresh > 0) {
      environment.FastForwardBy(absl::Seconds(4));
      environment.RunUntilIdle();
    }
    ASSERT_EQ(transport->requests.size(),
              static_cast<std::size_t>(refresh + 1));
    transport->Complete(refresh, SlidingPlaylist(0, 2),
                        "https://cdn.example/live.m3u8");
    environment.RunUntilIdle();
  }
  ASSERT_EQ(updates.size(), 3U);
  EXPECT_TRUE(updates[0].stale_targets.empty());
  EXPECT_TRUE(updates[1].stale_targets.empty());
  EXPECT_TRUE(updates[2].stale_targets.empty());
  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, EndListStopsFurtherRequests) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentation();
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();

  transport->Complete(0, LivePlaylist(0) + "#EXT-X-ENDLIST\n",
                      "https://cdn.example/live.m3u8");
  environment.RunUntilIdle();
  environment.FastForwardBy(absl::Minutes(1));

  ASSERT_EQ(updates.size(), 1U);
  EXPECT_TRUE(updates[0].status.ok());
  EXPECT_EQ(updates[0].presentation->type, PresentationType::kStatic);
  EXPECT_EQ(transport->requests.size(), 1U);
  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, EndListClosesTheOpenEndedMasterPeriod) {
  base::TestTaskEnvironment environment;
  Presentation master = *LivePresentation();
  master.duration = penumbra::TimeDelta::Unknown();
  Period open_period = *master.periods[0];
  open_period.duration = penumbra::TimeDelta::Unknown();
  master.periods[0] = Freeze(std::move(open_period));
  auto presentation = std::make_shared<const Presentation>(std::move(master));
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();

  transport->Complete(0, LivePlaylist(0) + "#EXT-X-ENDLIST\n",
                      "https://cdn.example/live.m3u8");
  environment.RunUntilIdle();

  ASSERT_EQ(updates.size(), 1U);
  ASSERT_TRUE(updates[0].status.ok()) << updates[0].status;
  const Presentation& refreshed = *updates[0].presentation;
  EXPECT_EQ(refreshed.type, PresentationType::kStatic);
  EXPECT_EQ(refreshed.duration, Delta(8));
  EXPECT_EQ(refreshed.periods[0]->duration, Delta(8));
  EXPECT_FALSE(refreshed.live.has_value());
  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, StopCancelsInFlightPlaylistRequest) {
  base::TestTaskEnvironment environment;
  auto presentation = LivePresentation();
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();
  ASSERT_EQ(transport->requests.size(), 1U);

  (*refresher)->Stop();
  environment.RunUntilIdle();
  EXPECT_TRUE(*transport->cancellations[0]);
  transport->Complete(0, LivePlaylist(0), "https://cdn.example/live.m3u8");
  environment.RunUntilIdle();
  EXPECT_TRUE(updates.empty());
}

std::string DatedPlaylist(std::int64_t first_sequence,
                          std::int64_t segment_count,
                          const std::string& date_time) {
  std::string playlist =
      "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:" +
      std::to_string(first_sequence) +
      "\n#EXT-X-PROGRAM-DATE-TIME:" + date_time + "\n";
  for (std::int64_t offset = 0; offset < segment_count; ++offset) {
    playlist.append("#EXTINF:4,\nsegment");
    playlist.append(std::to_string(first_sequence + offset));
    playlist.append(".ts\n");
  }
  return playlist;
}

struct RenditionRefreshHarness {
  RenditionRefreshHarness() {
    presentation = LivePresentationWithAudio();
    transport = std::make_shared<ManualTransport>();
    runner =
        environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  }

  void Create(bool include_credentials = false,
              std::optional<HlsRefreshCmcd> cmcd = std::nullopt) {
    auto created = HlsMediaPlaylistRefresher::Create(
        {.presentation = presentation,
         .targets = {VideoTarget(presentation), AudioTarget(presentation)},
         .transport = transport,
         .runner = runner,
         .max_playlist_bytes = std::size_t{1} << 20,
         .strict = false,
         .stale_playlist_failover = true,
         .include_credentials = include_credentials,
         .cmcd = std::move(cmcd),
         .clock = &environment.clock(),
         .on_update = [this](HlsMediaPlaylistRefreshUpdate update) {
           updates.push_back(std::move(update));
         }});
    ASSERT_TRUE(created.ok()) << created.status();
    refresher = *std::move(created);
    runner->PostTask([this] { refresher->Start(); });
    environment.RunUntilIdle();
  }

  void Respond(std::size_t index, const std::string& body) {
    transport->Complete(index, body, transport->requests.at(index).url);
    environment.RunUntilIdle();
  }

  void Finish() {
    refresher->Stop();
    environment.RunUntilIdle();
  }

  const Track* Find(std::size_t update, const char* id) const {
    return updates.at(update).presentation->periods[0]->FindTrack(TrackId(id));
  }

  base::TestTaskEnvironment environment;
  std::shared_ptr<const Presentation> presentation;
  std::shared_ptr<ManualTransport> transport;
  std::shared_ptr<base::SequencedTaskRunner> runner;
  std::unique_ptr<HlsMediaPlaylistRefresher> refresher;
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
};

TEST(HlsMediaPlaylistRefresherTest,
     SequentialRenditionRefreshesToleratesNonOverlappingStaleSnapshots) {
  RenditionRefreshHarness harness;
  harness.Create();
  ASSERT_EQ(harness.transport->requests.size(), 1U);
  harness.Respond(0, SlidingPlaylist(0, 3));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  harness.Respond(1, SlidingPlaylist(0, 3));
  ASSERT_EQ(harness.updates.size(), 2U);
  ASSERT_TRUE(harness.updates[1].status.ok()) << harness.updates[1].status;
  ASSERT_TRUE(harness.updates[1].presentation->live.has_value());
  EXPECT_EQ(harness.updates[1].presentation->live->window_start,
            test_data::Seconds(0));
  EXPECT_EQ(harness.updates[1].presentation->live->window_end,
            test_data::Seconds(12));

  harness.environment.FastForwardBy(absl::Seconds(4));
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.transport->requests[2].url,
            "https://cdn.example/live.m3u8");
  harness.Respond(2, SlidingPlaylist(3, 3));
  ASSERT_EQ(harness.updates.size(), 3U);
  ASSERT_TRUE(harness.updates[2].status.ok()) << harness.updates[2].status;
  EXPECT_EQ(harness.Find(2, "v1")->segments.Index()->FirstSequenceNumber(), 3);
  EXPECT_EQ(harness.Find(2, "a1")->segments.Index()->FirstSequenceNumber(), 0);
  EXPECT_EQ(harness.updates[2].presentation->live->window_start,
            test_data::Seconds(0));
  EXPECT_EQ(harness.updates[2].presentation->live->window_end,
            test_data::Seconds(12));

  ASSERT_EQ(harness.transport->requests.size(), 4U);
  EXPECT_EQ(harness.transport->requests[3].url,
            "https://cdn.example/audio.m3u8");
  harness.Respond(3, SlidingPlaylist(3, 3));
  ASSERT_EQ(harness.updates.size(), 4U);
  ASSERT_TRUE(harness.updates[3].status.ok()) << harness.updates[3].status;
  EXPECT_EQ(harness.updates[3].presentation->live->window_start,
            test_data::Seconds(12));
  EXPECT_EQ(harness.updates[3].presentation->live->window_end,
            test_data::Seconds(24));
  harness.Finish();
}

TEST(HlsMediaPlaylistRefresherTest,
     PersistentlyDisjointRenditionWindowsAreRejectedAfterBothRefresh) {
  RenditionRefreshHarness harness;
  harness.Create();
  harness.Respond(0, SlidingPlaylist(0, 3));
  harness.Respond(1, SlidingPlaylist(0, 3));
  harness.environment.FastForwardBy(absl::Seconds(4));
  harness.Respond(2, SlidingPlaylist(3, 3));
  ASSERT_EQ(harness.updates.size(), 3U);
  ASSERT_TRUE(harness.updates[2].status.ok()) << harness.updates[2].status;

  ASSERT_EQ(harness.transport->requests.size(), 4U);
  harness.Respond(3, SlidingPlaylist(9, 3));
  ASSERT_EQ(harness.updates.size(), 4U);
  ASSERT_FALSE(harness.updates[3].status.ok());
  const auto detail = base::GetErrorDetail(harness.updates[3].status);
  ASSERT_TRUE(detail.ok() && detail->has_value());
  EXPECT_EQ(detail->value().code, base::ErrorCode::kManifestInvalid);
  harness.Finish();
}

TEST(HlsMediaPlaylistRefresherTest, AlignsRenditionsByProgramDateTimeAnchors) {
  RenditionRefreshHarness harness;
  harness.Create();
  harness.Respond(0, DatedPlaylist(0, 3, "2026-01-01T00:00:00Z"));
  harness.Respond(1, DatedPlaylist(0, 3, "2026-01-01T00:00:04Z"));
  ASSERT_EQ(harness.updates.size(), 2U);
  ASSERT_TRUE(harness.updates[1].status.ok()) << harness.updates[1].status;
  const SegmentIndex* video = harness.Find(1, "v1")->segments.Index();
  const SegmentIndex* audio = harness.Find(1, "a1")->segments.Index();
  ASSERT_NE(video, nullptr);
  ASSERT_NE(audio, nullptr);
  EXPECT_EQ(video->Start(), test_data::Seconds(0));
  EXPECT_EQ(audio->Start(), test_data::Seconds(4));
  EXPECT_EQ(harness.updates[1].presentation->live->window_start,
            test_data::Seconds(4));
  EXPECT_EQ(harness.updates[1].presentation->live->window_end,
            test_data::Seconds(12));
  harness.Finish();
}

TEST(HlsMediaPlaylistRefresherTest, AlignsEarlierRenditionBeforeFirstOne) {
  RenditionRefreshHarness harness;
  harness.Create();
  harness.Respond(0, DatedPlaylist(0, 3, "2026-01-01T00:00:08Z"));
  harness.Respond(1, DatedPlaylist(0, 3, "2026-01-01T00:00:00Z"));
  ASSERT_EQ(harness.updates.size(), 2U);
  ASSERT_TRUE(harness.updates[1].status.ok()) << harness.updates[1].status;
  EXPECT_EQ(harness.Find(1, "v1")->segments.Index()->Start(),
            test_data::Seconds(0));
  EXPECT_EQ(harness.Find(1, "a1")->segments.Index()->Start(),
            test_data::Seconds(-8));
  harness.Finish();
}

TEST(HlsMediaPlaylistRefresherTest, UsesImportedMultivariantVariables) {
  Presentation base = *LivePresentation();
  base.hls = HlsPresentationExtension();
  base.hls->variables.emplace("host", "edge.example");
  auto presentation = std::make_shared<const Presentation>(std::move(base));
  base::TestTaskEnvironment environment;
  auto transport = std::make_shared<ManualTransport>();
  auto runner =
      environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  auto refresher = HlsMediaPlaylistRefresher::Create(
      {.presentation = presentation,
       .targets = {VideoTarget(presentation)},
       .transport = transport,
       .runner = runner,
       .cmcd = std::nullopt,
       .clock = &environment.clock(),
       .on_update = [&updates](HlsMediaPlaylistRefreshUpdate update) {
         updates.push_back(std::move(update));
       }});
  ASSERT_TRUE(refresher.ok()) << refresher.status();
  runner->PostTask([&refresher] { (*refresher)->Start(); });
  environment.RunUntilIdle();
  ASSERT_EQ(transport->requests.size(), 1U);
  transport->Complete(0,
                      "#EXTM3U\n#EXT-X-DEFINE:IMPORT=\"host\"\n"
                      "#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
                      "#EXTINF:4,\nhttps://{$host}/segment0.ts\n"
                      "#EXTINF:4,\nhttps://{$host}/segment1.ts\n",
                      "https://cdn.example/live.m3u8");
  environment.RunUntilIdle();
  ASSERT_EQ(updates.size(), 1U);
  ASSERT_TRUE(updates[0].status.ok()) << updates[0].status;
  const auto* const track =
      updates[0].presentation->periods[0]->FindTrack(TrackId("v1"));
  ASSERT_NE(track, nullptr);
  ASSERT_TRUE(track->segments.is_resolved());
  EXPECT_EQ(track->segments.Index()->At(0).uri,
            "https://edge.example/segment0.ts");
  ASSERT_TRUE(updates[0].presentation->hls.has_value());
  EXPECT_EQ(updates[0].presentation->hls->variables.at("host"), "edge.example");
  (*refresher)->Stop();
  environment.RunUntilIdle();
}

TEST(HlsMediaPlaylistRefresherTest, UnknownImportedVariableFailsTheRefresh) {
  RenditionRefreshHarness harness;
  harness.Create();
  harness.Respond(0,
                  "#EXTM3U\n#EXT-X-DEFINE:IMPORT=\"host\"\n"
                  "#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:0\n"
                  "#EXTINF:4,\nhttps://{$host}/segment0.ts\n");
  ASSERT_EQ(harness.updates.size(), 1U);
  EXPECT_FALSE(harness.updates[0].status.ok());
  harness.Finish();
}

TEST(HlsMediaPlaylistRefresherTest, PropagatesCredentialsToPlaylistRequests) {
  RenditionRefreshHarness harness;
  harness.Create(true);
  harness.Respond(0, SlidingPlaylist(0, 3));
  harness.Respond(1, SlidingPlaylist(0, 3));
  harness.environment.FastForwardBy(absl::Seconds(4));
  ASSERT_GE(harness.transport->requests.size(), 3U);
  for (const penumbra::HttpRequest& request : harness.transport->requests) {
    EXPECT_TRUE(request.include_credentials) << request.url;
  }
  harness.Finish();
}

TEST(HlsMediaPlaylistRefresherTest, AddsCmcdHeadersToPlaylistRequests) {
  RenditionRefreshHarness harness;
  harness.Create(false, HlsRefreshCmcd{.query = false,
                                       .session_id = "session-1",
                                       .content_id = "episode-1"});
  ASSERT_EQ(harness.transport->requests.size(), 1U);
  const penumbra::HttpRequest& request = harness.transport->requests[0];
  EXPECT_EQ(request.url.find("CMCD="), std::string::npos);
  bool found = false;
  for (const penumbra::HttpHeader& header : request.headers) {
    if (header.name == "CMCD-Session") {
      found = true;
      EXPECT_NE(header.value.find(",st=l"), std::string::npos);
    }
  }
  EXPECT_TRUE(found);
  harness.Finish();
}

TEST(HlsMediaPlaylistRefresherTest, CmcdQueryIsRemovedFromTheResolvedUrl) {
  RenditionRefreshHarness harness;
  harness.Create(false, HlsRefreshCmcd{.query = true,
                                       .session_id = "session-1",
                                       .content_id = "episode-1"});
  ASSERT_EQ(harness.transport->requests.size(), 1U);
  const std::string wire = harness.transport->requests[0].url;
  EXPECT_NE(wire.find("CMCD="), std::string::npos);
  harness.transport->Complete(0, SlidingPlaylist(0, 3), wire);
  harness.environment.RunUntilIdle();
  ASSERT_EQ(harness.updates.size(), 1U);
  ASSERT_TRUE(harness.updates[0].status.ok()) << harness.updates[0].status;
  EXPECT_EQ(harness.updates[0].playlist_uri, "https://cdn.example/live.m3u8");
  harness.Finish();
}

TEST(HlsMediaPlaylistRefresherTest, OmitsCredentialsByDefault) {
  RenditionRefreshHarness harness;
  harness.Create();
  ASSERT_EQ(harness.transport->requests.size(), 1U);
  EXPECT_FALSE(harness.transport->requests[0].include_credentials);
  harness.Finish();
}

std::string LowLatencyPlaylist(std::int64_t first, std::int64_t count,
                               std::int64_t trailing_parts,
                               std::string_view control) {
  std::string text =
      "#EXTM3U\n#EXT-X-VERSION:9\n#EXT-X-TARGETDURATION:4\n"
      "#EXT-X-PART-INF:PART-TARGET=1.0\n#EXT-X-SERVER-CONTROL:" +
      std::string(control) +
      "\n#EXT-X-MEDIA-SEQUENCE:" + std::to_string(first) + "\n";
  for (std::int64_t index = 0; index < count; ++index) {
    text += "#EXTINF:4.0,\nseg" + std::to_string(first + index) + ".m4s\n";
  }
  for (std::int64_t part = 0; part < trailing_parts; ++part) {
    text += "#EXT-X-PART:DURATION=1.0,URI=\"seg" +
            std::to_string(first + count) + "." + std::to_string(part) +
            ".m4s\"\n";
  }
  return text;
}

std::string LowLatencyDelta(std::int64_t first, std::int64_t skipped,
                            std::int64_t count, std::int64_t trailing_parts,
                            std::string_view control) {
  std::string text =
      "#EXTM3U\n#EXT-X-VERSION:9\n#EXT-X-TARGETDURATION:4\n"
      "#EXT-X-PART-INF:PART-TARGET=1.0\n#EXT-X-SERVER-CONTROL:" +
      std::string(control) +
      "\n#EXT-X-MEDIA-SEQUENCE:" + std::to_string(first) +
      "\n#EXT-X-SKIP:SKIPPED-SEGMENTS=" + std::to_string(skipped) + "\n";
  for (std::int64_t index = skipped; index < count; ++index) {
    text += "#EXTINF:4.0,\nseg" + std::to_string(first + index) + ".m4s\n";
  }
  for (std::int64_t part = 0; part < trailing_parts; ++part) {
    text += "#EXT-X-PART:DURATION=1.0,URI=\"seg" +
            std::to_string(first + count) + "." + std::to_string(part) +
            ".m4s\"\n";
  }
  return text;
}

constexpr std::string_view kLowLatencyControl =
    "CAN-BLOCK-RELOAD=YES,CAN-SKIP-UNTIL=24.0,PART-HOLD-BACK=3.0";

struct LowLatencyHarness {
  explicit LowLatencyHarness(bool blocking = true, bool delta = true,
                             std::size_t max_bytes = std::size_t{1} << 20) {
    presentation = LivePresentation();
    transport = std::make_shared<ManualTransport>();
    runner =
        environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
    auto created = HlsMediaPlaylistRefresher::Create(
        {.presentation = presentation,
         .targets = {VideoTarget(presentation)},
         .transport = transport,
         .runner = runner,
         .max_playlist_bytes = max_bytes,
         .strict = false,
         .stale_playlist_failover = true,
         .blocking_reload = blocking,
         .delta_updates = delta,
         .blocking_reload_timeout_factor = 4.0,
         .include_credentials = false,
         .cmcd = std::nullopt,
         .clock = &environment.clock(),
         .on_update = [this](HlsMediaPlaylistRefreshUpdate update) {
           const std::string uri = update.playlist_uri;
           const bool failed = !update.status.ok();
           updates.push_back(std::move(update));
           if (failed && on_failure) {
             on_failure(uri);
           }
         }});
    EXPECT_TRUE(created.ok()) << created.status();
    refresher = *std::move(created);
    runner->PostTask([this] { refresher->Start(); });
    environment.RunUntilIdle();
  }

  void Fail(std::size_t index) {
    transport->Error(index, absl::DeadlineExceededError("read timeout"));
    environment.RunUntilIdle();
  }

  void Respond(std::size_t index, const std::string& body) {
    transport->Complete(index, body, transport->requests.at(index).url);
    environment.RunUntilIdle();
  }

  [[nodiscard]] std::string Url(std::size_t index) const {
    return transport->requests.at(index).url;
  }

  [[nodiscard]] std::size_t SegmentCount(std::size_t update) const {
    const Track* const track =
        updates.at(update).presentation->periods[0]->FindTrack(TrackId("v1"));
    return track->segments.Index()->size();
  }

  void Finish() {
    refresher->Stop();
    environment.RunUntilIdle();
  }

  base::TestTaskEnvironment environment;
  std::shared_ptr<const Presentation> presentation;
  std::shared_ptr<ManualTransport> transport;
  std::shared_ptr<base::SequencedTaskRunner> runner;
  std::unique_ptr<HlsMediaPlaylistRefresher> refresher;
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
  std::function<void(const std::string&)> on_failure;
};

TEST(HlsLowLatencyRefreshTest, BlockingReloadsReplacePollingWithoutWaiting) {
  LowLatencyHarness harness;
  ASSERT_EQ(harness.transport->requests.size(), 1U);
  EXPECT_EQ(harness.Url(0), "https://cdn.example/live.m3u8");
  harness.Respond(0, LowLatencyPlaylist(0, 4, 2, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  EXPECT_EQ(
      harness.Url(1),
      "https://cdn.example/live.m3u8?_HLS_msn=4&_HLS_part=2&_HLS_skip=YES");
  harness.Respond(1, LowLatencyPlaylist(0, 4, 3, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_NE(harness.Url(2).find("_HLS_msn=4&_HLS_part=3"), std::string::npos)
      << harness.Url(2);
  harness.Respond(2, LowLatencyPlaylist(1, 4, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 4U);
  EXPECT_NE(harness.Url(3).find("_HLS_msn=5&_HLS_part=0"), std::string::npos)
      << harness.Url(3);
  EXPECT_EQ(harness.environment.NextPendingTaskDelay(), absl::Seconds(16));
  ASSERT_EQ(harness.updates.size(), 3U);
  for (const auto& update : harness.updates) {
    EXPECT_TRUE(update.status.ok()) << update.status;
    EXPECT_EQ(update.playlist_uri, "https://cdn.example/live.m3u8");
  }
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, PublishesTheOpenSegmentAndTheProfileInputs) {
  LowLatencyHarness harness;
  harness.transport->protocol = penumbra::HttpProtocol::kHttp1_1;
  harness.Respond(0, LowLatencyPlaylist(0, 4, 2, kLowLatencyControl));
  harness.transport->protocol = penumbra::HttpProtocol::kHttp2;
  harness.Respond(1, LowLatencyPlaylist(0, 4, 3, kLowLatencyControl));
  ASSERT_EQ(harness.updates.size(), 2U);
  const Presentation& first = *harness.updates[0].presentation;
  ASSERT_TRUE(first.hls.has_value());
  EXPECT_EQ(first.hls->playlist_protocol, penumbra::HttpProtocol::kHttp1_1);
  EXPECT_EQ(first.hls->part_target_duration, Delta(1));
  EXPECT_TRUE(first.hls->can_block_reload);
  ASSERT_TRUE(first.live.has_value());
  EXPECT_EQ(first.live->window_end, test_data::Seconds(16));
  EXPECT_EQ(first.live->partial_window_end, test_data::Seconds(18));
  const SegmentIndex* index =
      first.periods[0]->FindTrack(TrackId("v1"))->segments.Index();
  ASSERT_NE(index->OpenSegment(), nullptr);
  EXPECT_EQ(index->OpenSegment()->segment.sequence_number, 4);
  EXPECT_EQ(index->OpenSegment()->segment.hls_parts.size(), 2U);
  const HlsLowLatencyDecision refused = DecideHlsLowLatency(first, {});
  EXPECT_FALSE(refused.low_latency);
  EXPECT_NE(refused.reason.find("HTTP/2 or HTTP/3"), std::string::npos)
      << refused.reason;
  const Presentation& second = *harness.updates[1].presentation;
  EXPECT_EQ(second.hls->playlist_protocol, penumbra::HttpProtocol::kHttp2);
  EXPECT_EQ(second.live->window_end, test_data::Seconds(16));
  EXPECT_EQ(second.live->partial_window_end, test_data::Seconds(19));
  EXPECT_NE(DecideHlsLowLatency(second, {}).reason, refused.reason);
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, PollsOnItsOwnScheduleWhenBlockingIsDisabled) {
  LowLatencyHarness harness(false, false);
  harness.Respond(0, LowLatencyPlaylist(0, 4, 2, kLowLatencyControl));
  EXPECT_EQ(harness.transport->requests.size(), 1U);
  harness.environment.FastForwardBy(absl::Seconds(4));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  EXPECT_EQ(harness.Url(1), "https://cdn.example/live.m3u8");
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, DeltaUpdatesMergeIntoTheFullPlaylist) {
  LowLatencyHarness harness;
  harness.Respond(0, LowLatencyPlaylist(0, 8, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  EXPECT_NE(harness.Url(1).find("_HLS_skip=YES"), std::string::npos);
  harness.Respond(1, LowLatencyDelta(0, 6, 9, 0, kLowLatencyControl));
  ASSERT_EQ(harness.updates.size(), 2U);
  ASSERT_TRUE(harness.updates[1].status.ok()) << harness.updates[1].status;
  EXPECT_EQ(harness.SegmentCount(0), 8U);
  EXPECT_EQ(harness.SegmentCount(1), 9U);
  EXPECT_EQ(harness.transport->requests.size(), 3U);
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, MissingDeltaHistoryCostsOneFullReload) {
  LowLatencyHarness harness;
  harness.Respond(0, LowLatencyPlaylist(10, 4, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  harness.Respond(1, LowLatencyDelta(12, 6, 8, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2), "https://cdn.example/live.m3u8");
  EXPECT_EQ(harness.updates.size(), 1U);
  harness.Respond(2, LowLatencyPlaylist(12, 8, 0, kLowLatencyControl));
  ASSERT_EQ(harness.updates.size(), 2U);
  EXPECT_TRUE(harness.updates[1].status.ok()) << harness.updates[1].status;
  EXPECT_EQ(harness.SegmentCount(1), 8U);
  ASSERT_EQ(harness.transport->requests.size(), 4U);
  EXPECT_NE(harness.Url(3).find("_HLS_msn=20"), std::string::npos);
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest,
     OversizedReconstructedDeltaFallsBackToAFullReload) {
  const std::string full = LowLatencyPlaylist(0, 8, 0, kLowLatencyControl);
  LowLatencyHarness harness(true, true, full.size());
  harness.Respond(0, full);
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  harness.Respond(1, LowLatencyDelta(0, 6, 9, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2), "https://cdn.example/live.m3u8");
  EXPECT_EQ(harness.updates.size(), 1U);
  harness.Respond(2, LowLatencyPlaylist(1, 8, 0, kLowLatencyControl));
  ASSERT_EQ(harness.updates.size(), 2U);
  EXPECT_TRUE(harness.updates[1].status.ok()) << harness.updates[1].status;
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, OversizedFullPlaylistStillFails) {
  const std::string full = LowLatencyPlaylist(0, 8, 0, kLowLatencyControl);
  LowLatencyHarness harness(true, true, full.size() - 1);
  harness.Respond(0, full);
  ASSERT_EQ(harness.updates.size(), 1U);
  EXPECT_FALSE(harness.updates[0].status.ok());
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, BadRequestResyncsWithoutReportingAFailure) {
  LowLatencyHarness harness;
  harness.Respond(0, LowLatencyPlaylist(0, 4, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  harness.transport->Reject(1, 400);
  harness.environment.RunUntilIdle();
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2), "https://cdn.example/live.m3u8");
  EXPECT_EQ(harness.updates.size(), 1U);
  harness.Respond(2, LowLatencyPlaylist(0, 5, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 4U);
  EXPECT_NE(harness.Url(3).find("_HLS_msn=5"), std::string::npos);
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, UnavailableAfterBlockingRetriesWithBackoff) {
  LowLatencyHarness harness;
  harness.Respond(0, LowLatencyPlaylist(0, 4, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  harness.transport->Reject(1, 503);
  harness.environment.RunUntilIdle();
  ASSERT_EQ(harness.updates.size(), 2U);
  EXPECT_EQ(harness.updates[1].http_status, 503);
  EXPECT_FALSE(harness.updates[1].status.ok());
  harness.environment.FastForwardBy(absl::Milliseconds(499));
  EXPECT_EQ(harness.transport->requests.size(), 2U);
  harness.environment.FastForwardBy(absl::Milliseconds(1));
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_NE(harness.Url(2).find("_HLS_msn=4"), std::string::npos);
  harness.transport->Reject(2, 503);
  harness.environment.RunUntilIdle();
  harness.environment.FastForwardBy(absl::Milliseconds(999));
  EXPECT_EQ(harness.transport->requests.size(), 3U);
  harness.environment.FastForwardBy(absl::Milliseconds(1));
  EXPECT_EQ(harness.transport->requests.size(), 4U);
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest,
     NativeTimeoutOfABlockingRequestFallsBackToPlain) {
  LowLatencyHarness harness;
  harness.Respond(0, LowLatencyPlaylist(0, 4, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  EXPECT_NE(harness.Url(1).find("_HLS_msn=4"), std::string::npos);
  harness.Fail(1);
  harness.environment.FastForwardBy(absl::Seconds(1));
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2), "https://cdn.example/live.m3u8");
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, AdaptiveRecoveryCannotShortenTheRetryBackoff) {
  LowLatencyHarness harness;
  harness.on_failure = [&harness](const std::string& uri) {
    harness.refresher->DeferRetry(uri, absl::ZeroDuration());
  };
  harness.Respond(0, LowLatencyPlaylist(0, 4, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  harness.transport->Reject(1, 503);
  harness.environment.RunUntilIdle();
  ASSERT_EQ(harness.updates.size(), 2U);
  EXPECT_EQ(harness.transport->requests.size(), 2U);
  harness.environment.FastForwardBy(absl::Milliseconds(499));
  EXPECT_EQ(harness.transport->requests.size(), 2U);
  harness.environment.FastForwardBy(absl::Milliseconds(1));
  EXPECT_EQ(harness.transport->requests.size(), 3U);
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest,
     BlockingRequestTimesOutAndFallsBackToAPlainReload) {
  LowLatencyHarness harness;
  harness.Respond(0, LowLatencyPlaylist(0, 4, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 2U);
  harness.environment.FastForwardBy(absl::Seconds(15));
  EXPECT_EQ(harness.transport->requests.size(), 2U);
  EXPECT_FALSE(*harness.transport->cancellations[1]);
  harness.environment.FastForwardBy(absl::Seconds(1));
  EXPECT_TRUE(*harness.transport->cancellations[1]);
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2), "https://cdn.example/live.m3u8");
  EXPECT_EQ(harness.updates.size(), 1U);
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, AnAnsweredBlockingRequestIsNotTimedOut) {
  LowLatencyHarness harness;
  harness.Respond(0, LowLatencyPlaylist(0, 4, 0, kLowLatencyControl));
  harness.Respond(1, LowLatencyPlaylist(0, 5, 0, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  harness.environment.FastForwardBy(absl::Seconds(16));
  EXPECT_FALSE(*harness.transport->cancellations[1]);
  EXPECT_TRUE(*harness.transport->cancellations[2]);
  EXPECT_EQ(harness.transport->requests.size(), 4U);
  EXPECT_EQ(harness.Url(3), "https://cdn.example/live.m3u8");
  harness.Finish();
}

TEST(HlsLowLatencyRefreshTest, ABlockingVideoReloadYieldsToADueAudioReload) {
  RenditionRefreshHarness harness;
  harness.Create();
  std::size_t blocking = 0;
  std::size_t answered = 0;
  for (int step = 0; step < 200 && blocking == 0; ++step) {
    if (harness.transport->requests.size() == answered) {
      harness.environment.FastForwardBy(absl::Milliseconds(100));
      continue;
    }
    const std::size_t last = harness.transport->requests.size() - 1;
    const std::string url = harness.transport->requests[last].url;
    if (url.find("_HLS_msn=") != std::string::npos) {
      blocking = last;
      break;
    }
    answered = last + 1;
    if (url.find("audio") != std::string::npos) {
      harness.Respond(last, SlidingPlaylist(0, 3));
    } else {
      harness.Respond(last, LowLatencyPlaylist(0, 4, 0, kLowLatencyControl));
    }
  }
  ASSERT_NE(blocking, 0U);
  EXPECT_FALSE(*harness.transport->cancellations[blocking]);
  const std::size_t before = harness.transport->requests.size();
  harness.environment.FastForwardBy(absl::Seconds(15));
  EXPECT_TRUE(*harness.transport->cancellations[blocking]);
  bool audio_refreshed = false;
  for (int step = 0; step < 50 && !audio_refreshed; ++step) {
    if (harness.transport->requests.size() == answered) {
      harness.environment.FastForwardBy(absl::Milliseconds(100));
      continue;
    }
    const std::size_t last = harness.transport->requests.size() - 1;
    answered = last + 1;
    if (harness.transport->requests[last].url.find("audio") !=
        std::string::npos) {
      audio_refreshed = last >= before;
    } else {
      harness.Respond(last, LowLatencyPlaylist(0, 4, 0, kLowLatencyControl));
    }
  }
  EXPECT_TRUE(audio_refreshed);
  harness.Finish();
}

constexpr std::string_view kHighPlaylist = "https://cdn.example/high.m3u8";

std::shared_ptr<const Presentation> LivePresentationWithTwoVideos() {
  Presentation presentation = *LivePresentationWithAudio();
  Period period = *presentation.periods[0];
  Track high = MakeVideoTrack("v2", 4'000'000, 1080, nullptr);
  IndexLocation location;
  location.uri = std::string(kHighPlaylist);
  high.segments = SegmentIndexProvider::Deferred(std::move(location));
  period.switching_sets.push_back(test_data::MakeSet(
      "video-high", penumbra::StreamType::kVideo, {std::move(high)}));
  presentation.periods[0] = Freeze(std::move(period));
  return std::make_shared<const Presentation>(std::move(presentation));
}

std::string WithRenditionReport(const std::string& playlist,
                                std::string_view uri,
                                std::string_view attributes) {
  return playlist + "#EXT-X-RENDITION-REPORT:URI=\"" + std::string(uri) +
         "\"," + std::string(attributes) + "\n";
}

struct RenditionSwitchHarness {
  explicit RenditionSwitchHarness(bool use_reports = true) {
    presentation = LivePresentationWithTwoVideos();
    transport = std::make_shared<ManualTransport>();
    runner =
        environment.CreateSequencedTaskRunner(base::TaskPriority::kControl);
    auto created = HlsMediaPlaylistRefresher::Create(
        {.presentation = presentation,
         .targets = {VideoTarget(presentation)},
         .transport = transport,
         .runner = runner,
         .max_playlist_bytes = std::size_t{1} << 20,
         .strict = false,
         .stale_playlist_failover = true,
         .blocking_reload = true,
         .delta_updates = false,
         .use_rendition_reports = use_reports,
         .blocking_reload_timeout_factor = 4.0,
         .include_credentials = false,
         .cmcd = std::nullopt,
         .clock = &environment.clock(),
         .on_update = [this](HlsMediaPlaylistRefreshUpdate update) {
           updates.push_back(std::move(update));
         }});
    EXPECT_TRUE(created.ok()) << created.status();
    refresher = *std::move(created);
    runner->PostTask([this] { refresher->Start(); });
    environment.RunUntilIdle();
  }

  void SwitchToHigh() {
    runner->PostTask([this] {
      refresher->UpdateSelection(presentation,
                                 {{.track = TrackId("v2"),
                                   .uri = std::string(kHighPlaylist),
                                   .video = true}});
    });
    environment.RunUntilIdle();
  }

  void Respond(std::size_t index, const std::string& body) {
    transport->Complete(index, body, transport->requests.at(index).url);
    environment.RunUntilIdle();
  }

  [[nodiscard]] std::string Url(std::size_t index) const {
    return transport->requests.at(index).url;
  }

  void Finish() {
    refresher->Stop();
    environment.RunUntilIdle();
  }

  base::TestTaskEnvironment environment;
  std::shared_ptr<const Presentation> presentation;
  std::shared_ptr<ManualTransport> transport;
  std::shared_ptr<base::SequencedTaskRunner> runner;
  std::unique_ptr<HlsMediaPlaylistRefresher> refresher;
  std::vector<HlsMediaPlaylistRefreshUpdate> updates;
};

TEST(HlsMediaPlaylistRefresherTest,
     ResolvesNewRenditionsOfAFinishedPresentationIndependently) {
  RenditionSwitchHarness run;
  const std::string ended = SlidingPlaylist(0, 3) + "#EXT-X-ENDLIST\n";
  run.Respond(0, ended);
  ASSERT_EQ(run.updates.size(), 1U);
  ASSERT_TRUE(run.updates[0].status.ok()) << run.updates[0].status;
  const auto finished = run.updates[0].presentation;
  ASSERT_EQ(finished->type, PresentationType::kStatic);
  ASSERT_EQ(finished->duration, Delta(12));

  const HlsMediaPlaylistTarget video{
      .track = TrackId("v2"), .uri = std::string(kHighPlaylist), .video = true};
  const auto audio = AudioTarget(finished);
  run.refresher->UpdateSelection(finished, {video, audio});
  run.environment.RunUntilIdle();
  ASSERT_EQ(run.transport->requests.size(), 2U);
  EXPECT_EQ(run.Url(1), video.uri);
  run.Respond(1, SlidingPlaylist(0, 2) + "#EXT-X-ENDLIST\n");
  ASSERT_EQ(run.updates.size(), 2U);
  ASSERT_TRUE(run.updates[1].status.ok()) << run.updates[1].status;
  EXPECT_EQ(run.updates[1].presentation->type, PresentationType::kStatic);
  EXPECT_EQ(run.updates[1].presentation->duration, Delta(12));
  ASSERT_EQ(run.transport->requests.size(), 3U);
  EXPECT_EQ(run.Url(2), audio.uri);
  run.Respond(2, ended);
  ASSERT_EQ(run.updates.size(), 3U);
  ASSERT_TRUE(run.updates[2].status.ok()) << run.updates[2].status;
  EXPECT_EQ(run.updates[2].presentation->type, PresentationType::kStatic);
  EXPECT_EQ(run.updates[2].presentation->duration, Delta(12));
  run.environment.FastForwardBy(absl::Minutes(1));
  EXPECT_EQ(run.transport->requests.size(), 3U);
  run.Finish();
}

TEST(HlsMediaPlaylistRefresherTest, RejectsALiveRenditionAfterEndList) {
  RenditionSwitchHarness run;
  run.Respond(0, SlidingPlaylist(0, 3) + "#EXT-X-ENDLIST\n");
  ASSERT_EQ(run.updates.size(), 1U);
  ASSERT_TRUE(run.updates[0].status.ok()) << run.updates[0].status;
  run.presentation = run.updates[0].presentation;
  run.SwitchToHigh();
  ASSERT_EQ(run.transport->requests.size(), 2U);
  run.Respond(1, SlidingPlaylist(0, 3));
  ASSERT_EQ(run.updates.size(), 2U);
  EXPECT_TRUE(absl::IsInvalidArgument(run.updates[1].status));
  run.Finish();
}

TEST(HlsRenditionReportTest, TheFirstRequestOfASwitchedRenditionIsDirected) {
  RenditionSwitchHarness harness;
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, kLowLatencyControl),
                             "high.m3u8", "LAST-MSN=7,LAST-PART=2"));
  harness.SwitchToHigh();
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2),
            "https://cdn.example/high.m3u8?_HLS_msn=7&_HLS_part=2");
  harness.Respond(2, LowLatencyPlaylist(4, 4, 3, kLowLatencyControl));
  ASSERT_EQ(harness.transport->requests.size(), 4U);
  EXPECT_NE(harness.Url(3).find("high.m3u8?_HLS_msn=8&_HLS_part=3"),
            std::string::npos)
      << harness.Url(3);
  harness.Finish();
}

TEST(HlsRenditionReportTest, ADotSegmentReportUriMatchesTheSwitchedRendition) {
  RenditionSwitchHarness harness;
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, kLowLatencyControl),
                             "sub/../high.m3u8", "LAST-MSN=7,LAST-PART=2"));
  harness.SwitchToHigh();
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2),
            "https://cdn.example/high.m3u8?_HLS_msn=7&_HLS_part=2");
  harness.Finish();
}

TEST(HlsRenditionReportTest, NoPlainTuneInRequestPrecedesTheDirectedOne) {
  RenditionSwitchHarness harness;
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, kLowLatencyControl),
                             "high.m3u8", "LAST-MSN=7,LAST-PART=2"));
  harness.SwitchToHigh();
  harness.Respond(2, LowLatencyPlaylist(4, 4, 3, kLowLatencyControl));
  for (const penumbra::HttpRequest& request : harness.transport->requests) {
    if (request.url.find("high.m3u8") != std::string::npos) {
      EXPECT_NE(request.url.find("_HLS_msn="), std::string::npos)
          << request.url;
    }
  }
  harness.Finish();
}

TEST(HlsRenditionReportTest, ATrackWithoutPartsIsSeededWithTheSequenceOnly) {
  RenditionSwitchHarness harness;
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, kLowLatencyControl),
                             "high.m3u8", "LAST-MSN=7"));
  harness.SwitchToHigh();
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2), "https://cdn.example/high.m3u8?_HLS_msn=7");
  harness.Finish();
}

TEST(HlsRenditionReportTest, TheSettingTurnsReportsOff) {
  RenditionSwitchHarness harness(false);
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, kLowLatencyControl),
                             "high.m3u8", "LAST-MSN=7,LAST-PART=2"));
  harness.SwitchToHigh();
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2), "https://cdn.example/high.m3u8");
  harness.Finish();
}

TEST(HlsRenditionReportTest, AStaleReportIsNotUsed) {
  RenditionSwitchHarness harness;
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, kLowLatencyControl),
                             "high.m3u8", "LAST-MSN=7,LAST-PART=2"));
  harness.environment.FastForwardBy(absl::Seconds(11));
  harness.SwitchToHigh();
  ASSERT_GE(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(harness.transport->requests.size() - 1),
            "https://cdn.example/high.m3u8");
  harness.Finish();
}

TEST(HlsRenditionReportTest, AReportFromAPlaylistWithoutBlockingIsNotUsed) {
  RenditionSwitchHarness harness;
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, "CAN-SKIP-UNTIL=24.0"),
                             "high.m3u8", "LAST-MSN=7,LAST-PART=2"));
  harness.SwitchToHigh();
  ASSERT_GE(harness.transport->requests.size(), 2U);
  EXPECT_EQ(harness.Url(harness.transport->requests.size() - 1),
            "https://cdn.example/high.m3u8");
  harness.Finish();
}

TEST(HlsRenditionReportTest, AReportNamingAnotherPlaylistIsNotUsed) {
  RenditionSwitchHarness harness;
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, kLowLatencyControl),
                             "other.m3u8", "LAST-MSN=7,LAST-PART=2"));
  harness.SwitchToHigh();
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  EXPECT_EQ(harness.Url(2), "https://cdn.example/high.m3u8");
  harness.Finish();
}

TEST(HlsRenditionReportTest, ARejectedDirectedRequestFallsBackToAPlainReload) {
  RenditionSwitchHarness harness;
  harness.Respond(
      0, WithRenditionReport(LowLatencyPlaylist(0, 4, 2, kLowLatencyControl),
                             "high.m3u8", "LAST-MSN=7,LAST-PART=2"));
  harness.SwitchToHigh();
  ASSERT_EQ(harness.transport->requests.size(), 3U);
  harness.transport->Reject(2, 400);
  harness.environment.RunUntilIdle();
  ASSERT_EQ(harness.transport->requests.size(), 4U);
  EXPECT_EQ(harness.Url(3), "https://cdn.example/high.m3u8");
  harness.Finish();
}

}
}
