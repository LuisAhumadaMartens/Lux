#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "fake_network.h"
#include "fake_port.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/rational.h"
#include "penumbra/interface/shared_bytes.h"
#include "player_fixture.h"
#include "umbra/base/url_redactor.h"
#include "umbra/manifest/dash_limits.h"
#include "umbra/player/events.h"
#include "umbra/player/media_error.h"
#include "umbra/player/player.h"
#include "umbra/player/source_router.h"
#include "umbra/source/http_byte_stream_provider.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"

namespace umbra::player::test {
namespace {

constexpr std::string_view kPrimary = "https://primary.example/";
constexpr std::string_view kAlternate = "https://alternate.example/";
constexpr double kDurationSeconds = 12.0;
constexpr int kSegmentCount = 12;
constexpr absl::Duration kStep = absl::Milliseconds(250);
constexpr int kMaxSteps = 400;

constexpr std::string_view kHlsMultivariant =
    "#EXTM3U\n"
    "#EXT-X-VERSION:7\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=100000,RESOLUTION=160x90,"
    "CODECS=\"vp09.00.10.08\"\n"
    "https://primary.example/video_low/index.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=100000,RESOLUTION=160x90,"
    "CODECS=\"vp09.00.10.08\"\n"
    "https://alternate.example/video_low/index.m3u8\n";

constexpr std::string_view kDashMpd =
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\" "
    "mediaPresentationDuration=\"PT12S\" minBufferTime=\"PT1S\" "
    "profiles=\"urn:mpeg:dash:profile:isoff-live:2011\">"
    "<BaseURL serviceLocation=\"primary\">https://primary.example/</BaseURL>"
    "<BaseURL serviceLocation=\"alternate\">https://alternate.example/"
    "</BaseURL>"
    "<Period><AdaptationSet contentType=\"video\" mimeType=\"video/mp4\" "
    "codecs=\"vp09.00.10.08\">"
    "<SegmentTemplate timescale=\"1\" duration=\"1\" startNumber=\"0\" "
    "initialization=\"video_low/init.mp4\" "
    "media=\"video_low/seg_$Number$.m4s\"/>"
    "<Representation id=\"low\" width=\"160\" height=\"90\" "
    "bandwidth=\"100000\"/>"
    "</AdaptationSet></Period></MPD>";

struct Delivery {
  std::string url;
  int status = 0;
};

class TwoOriginTransport final : public penumbra::HttpTransport {
 public:
  TwoOriginTransport(std::string manifest_url, std::string manifest)
      : manifest_url_(std::move(manifest_url)),
        manifest_(std::move(manifest)) {}

  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override {
    const std::vector<uint8_t> body = BodyFor(request.url);
    penumbra::test::HttpScript script;
    script.request_start = timeline_end_;
    script.response_start = timeline_end_ + absl::Milliseconds(1);
    script.completion = timeline_end_ + absl::Milliseconds(2);
    timeline_end_ = script.completion;
    if (primary_down_ && request.url.starts_with(kPrimary)) {
      script.status = 503;
    } else if (body.empty()) {
      script.status = 404;
    } else {
      std::size_t offset = 0;
      std::size_t length = body.size();
      script.status = 200;
      if (request.range.has_value()) {
        offset = std::min(static_cast<std::size_t>(request.range->offset),
                          body.size());
        length = std::min(static_cast<std::size_t>(
                              request.range->length.value_or(body.size())),
                          body.size() - offset);
        script.status = 206;
        script.headers.push_back(
            {.name = "Content-Range",
             .value = absl::StrCat("bytes ", offset, "-", offset + length - 1,
                                   "/", body.size())});
      }
      script.chunks.push_back(
          {.data = penumbra::SharedBytes::Copy(
               std::span<const uint8_t>(body).subspan(offset, length)),
           .arrival_time = script.completion});
    }
    deliveries_.push_back({.url = request.url, .status = script.status});
    auto transport = std::make_shared<penumbra::test::FakeHttpTransport>();
    absl::Status status = transport->SetScript(std::move(script));
    if (!status.ok()) {
      return status;
    }
    transports_.push_back(transport);
    return transport->Start(std::move(request), std::move(callbacks));
  }

  absl::Status Stop() override { return absl::OkStatus(); }

  void Pump() {
    const auto snapshot = transports_;
    for (const auto& transport : snapshot) {
      transport->Pump();
    }
  }

  void TakePrimaryDown() { primary_down_ = true; }

  [[nodiscard]] const std::vector<Delivery>& Deliveries() const {
    return deliveries_;
  }

 private:
  [[nodiscard]] std::vector<uint8_t> BodyFor(const std::string& url) const {
    if (url == manifest_url_) {
      return {manifest_.begin(), manifest_.end()};
    }
    std::string_view path = url;
    if (path.starts_with(kPrimary)) {
      path.remove_prefix(kPrimary.size());
    } else if (path.starts_with(kAlternate)) {
      path.remove_prefix(kAlternate.size());
    } else {
      return {};
    }
    std::ifstream input(absl::StrCat(LUX_HOST_FAILOVER_FIXTURE_DIR, "/", path),
                        std::ios::binary);
    return {std::istreambuf_iterator<char>(input),
            std::istreambuf_iterator<char>()};
  }

  std::string manifest_url_;
  std::string manifest_;
  bool primary_down_ = false;
  std::vector<Delivery> deliveries_;
  absl::Duration timeline_end_ = absl::ZeroDuration();
  std::vector<std::shared_ptr<penumbra::test::FakeHttpTransport>> transports_;
};

class HostFailoverPlayerTest : public PlayerFixture {
 protected:
  void Load(const std::string& manifest_url, std::string_view manifest) {
    transport_ = std::make_shared<TwoOriginTransport>(manifest_url,
                                                      std::string(manifest));
    auto redactor = std::make_shared<const base::UrlRedactor>();
    auto provider =
        source::HttpByteStreamProvider::Create({.transport = transport_,
                                                .runner = sequence_runner_,
                                                .redactor = redactor,
                                                .credentials = nullptr,
                                                .observer = nullptr,
                                                .clock = &env_.clock()},
                                               {});
    ASSERT_TRUE(provider.ok()) << provider.status();
    auto registry = std::make_shared<source::SchemeRegistry>();
    ASSERT_TRUE(registry->RegisterByteStream(*provider).ok());
    router_ = internal::CreateSourceResolver(
        std::make_shared<source::SourceResolver>(registry, redactor),
        sequence_runner_, transport_, redactor);
    source_factory_ = [this](std::string_view url) {
      internal::TextTrackRoutingOptions text_options;
      text_options.cue_memory_budget_bytes = std::size_t{1024} * 1024;
      return router_(url, nullptr, text_options, {}, false, {},
                     manifest::kDefaultDashMpdMaxBytes,
                     resolved_settings_.back());
    };
    Create();
    Do([this] {
      errors_ = player_->AddEventListener<ErrorEvent>(
          [this](const ErrorEvent&) { ++error_events_; });
      ended_ = player_->AddEventListener<EndedEvent>(
          [this](const EndedEvent&) { ++ended_events_; });
    });
    SetSrc(manifest_url);
    for (int step = 0; step < kMaxSteps && Fake() == nullptr; ++step) {
      Turn();
    }
    ASSERT_NE(Fake(), nullptr);
    ASSERT_EQ(Fake()->Config().streams.size(), 1U);
    track_ = Fake()->Config().streams.front().info.track_id;
    Do([this] { Fake()->SetMediaTime(penumbra::MediaTime::Zero()); });
  }

  void Turn() {
    transport_->Pump();
    env_.RunUntilIdle();
    Dispatch();
    env_.FastForwardBy(kStep);
  }

  void Buffer() {
    Do([this] {
      if (Fake() != nullptr) {
        static_cast<void>(Fake()->RequestData(track_, 15));
      }
    });
    Turn();
  }

  [[nodiscard]] std::string ErrorText() {
    std::string text = "none";
    Do([this, &text] {
      if (const std::optional<MediaError> error = player_->error();
          error.has_value()) {
        text = error->message();
      }
    });
    return text;
  }

  [[nodiscard]] double BufferedEndSeconds() {
    double end = 0.0;
    Do([this, &end] {
      if (Fake() == nullptr) {
        return;
      }
      for (const auto& sample : Fake()->Samples()) {
        const auto pts =
            penumbra::ToMediaTime(sample.pts, penumbra::Rounding::kNearest);
        const auto duration = penumbra::ToTimeDelta(
            sample.duration, penumbra::Rounding::kNearest);
        ASSERT_TRUE(pts.has_value() && duration.has_value());
        end = std::max(end, static_cast<double>(pts->InMicroseconds() +
                                                duration->InMicroseconds()) /
                                1e6);
      }
    });
    return end;
  }

  void Present() {
    if (Fake() == nullptr) {
      return;
    }
    const double target = std::min(presented_ + absl::ToDoubleSeconds(kStep),
                                   BufferedEndSeconds());
    presented_ = std::max(presented_, target);
    Do([this] {
      Fake()->SetMediaTime(penumbra::MediaTime::FromMicroseconds(
          static_cast<std::int64_t>(presented_ * 1e6)));
    });
  }

  [[nodiscard]] std::vector<Delivery> Segments(std::string_view origin,
                                               int status) const {
    std::vector<Delivery> segments;
    for (const Delivery& delivery : transport_->Deliveries()) {
      if (delivery.status == status && delivery.url.starts_with(origin) &&
          delivery.url.ends_with(".m4s")) {
        segments.push_back(delivery);
      }
    }
    return segments;
  }

  void ExpectPlaybackSurvivesPrimaryFailure() {
    StartPlayback();
    Do([this] { static_cast<void>(Fake()->RequestData(track_, 15)); });
    PortState(penumbra::PlayerState::kReady);
    PortState(penumbra::PlayerState::kPresenting);
    for (int step = 0; step < kMaxSteps &&
                       (presented_ < 0.5 || Segments(kPrimary, 200).size() < 2);
         ++step) {
      Buffer();
      Present();
    }
    ASSERT_GE(Segments(kPrimary, 200).size(), 2U);
    ASSERT_TRUE(Segments(kAlternate, 200).empty());
    double current_time = 0.0;
    Do([this, &current_time] { current_time = player_->current_time(); });
    ASSERT_GT(current_time, 0.0);
    const double failure_time = BufferedEndSeconds();
    ASSERT_LT(failure_time, kDurationSeconds - 2.0);

    transport_->TakePrimaryDown();
    for (int step = 0;
         step < kMaxSteps && Fake() != nullptr && !Fake()->InputEnded(track_);
         ++step) {
      Buffer();
      Present();
    }
    ASSERT_NE(Fake(), nullptr) << ErrorText();
    ASSERT_TRUE(Fake()->InputEnded(track_));
    for (int step = 0; step < kMaxSteps && Fake() != nullptr &&
                       presented_ < BufferedEndSeconds();
         ++step) {
      Present();
      Turn();
    }
    ASSERT_NE(Fake(), nullptr) << ErrorText();
    Do([this, &current_time] { current_time = player_->current_time(); });
    Dispatch();
    EXPECT_GT(current_time, failure_time);
    PortState(penumbra::PlayerState::kEndOfStream);
    Turn();

    EXPECT_FALSE(Segments(kPrimary, 503).empty());
    std::set<std::string> delivered;
    for (const std::string_view origin : {kPrimary, kAlternate}) {
      for (const Delivery& segment : Segments(origin, 200)) {
        delivered.insert(segment.url.substr(origin.size()));
      }
    }
    std::set<std::string> expected;
    for (int number = 0; number < kSegmentCount; ++number) {
      expected.insert(absl::StrCat("video_low/seg_", number, ".m4s"));
    }
    EXPECT_EQ(delivered, expected);
    EXPECT_FALSE(Segments(kAlternate, 200).empty());
    EXPECT_GT(BufferedEndSeconds(), failure_time);
    EXPECT_NEAR(BufferedEndSeconds(), kDurationSeconds, 0.05);
    bool ended = false;
    std::optional<MediaError> error;
    Do([this, &ended, &error, &current_time] {
      ended = player_->ended();
      error = player_->error();
      current_time = player_->current_time();
    });
    Dispatch();
    EXPECT_TRUE(ended);
    EXPECT_NEAR(current_time, kDurationSeconds, 0.05);
    EXPECT_EQ(ended_events_, 1);
    EXPECT_EQ(error_events_, 0);
    EXPECT_FALSE(error.has_value());
  }

  std::shared_ptr<TwoOriginTransport> transport_;
  internal::SourceResolverCallback router_;
  Subscription errors_;
  Subscription ended_;
  std::uint32_t track_ = 0;
  double presented_ = 0.0;
  int error_events_ = 0;
  int ended_events_ = 0;
};

TEST_F(HostFailoverPlayerTest, HlsPlaysToTheEndOnTheRedundantVariant) {
  ASSERT_NO_FATAL_FAILURE(
      Load("https://primary.example/master.m3u8", kHlsMultivariant));
  ASSERT_NO_FATAL_FAILURE(ExpectPlaybackSurvivesPrimaryFailure());
  EXPECT_TRUE(std::ranges::any_of(
      transport_->Deliveries(), [](const Delivery& delivery) {
        return delivery.url ==
                   "https://alternate.example/video_low/index.m3u8" &&
               delivery.status == 200;
      }));
}

TEST_F(HostFailoverPlayerTest, HlsDeclaredDotPathwayIsNotTheUnnamedPrimary) {
  std::string multivariant(kHlsMultivariant);
  constexpr std::string_view kAlternateUri =
      "\nhttps://alternate.example/video_low/index.m3u8";
  const std::size_t at = multivariant.find(kAlternateUri);
  ASSERT_NE(at, std::string::npos);
  multivariant.insert(at, ",PATHWAY-ID=\".\"");
  ASSERT_NO_FATAL_FAILURE(
      Load("https://primary.example/master.m3u8", multivariant));
  ASSERT_NO_FATAL_FAILURE(ExpectPlaybackSurvivesPrimaryFailure());
}

TEST_F(HostFailoverPlayerTest, DashPlaysToTheEndOnTheAlternativeBaseUrl) {
  ASSERT_NO_FATAL_FAILURE(
      Load("https://primary.example/manifest.mpd", kDashMpd));
  ASSERT_NO_FATAL_FAILURE(ExpectPlaybackSurvivesPrimaryFailure());
}

}
}
