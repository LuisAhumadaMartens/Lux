#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <iterator>
#include <limits>
#include <memory>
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
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/shared_bytes.h"
#include "player_fixture.h"
#include "umbra/fetch/backoff.h"
#include "umbra/manifest/dash_live.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/hls_live.h"
#include "umbra/manifest/hls_parser.h"
#include "umbra/manifest/presentation.h"
#include "umbra/pipeline/adaptive_source.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/player/media_error.h"
#include "umbra/player/player.h"
#include "umbra/player/time_ranges.h"

namespace umbra::player::test {
namespace {

constexpr std::string_view kOrigin = "https://live.example.test/";
constexpr double kTargetLatency = 6;
constexpr double kSeekThreshold = 1;

std::string HlsPlaylist(int first_sequence) {
  std::string playlist =
      absl::StrCat("#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:",
                   first_sequence, "\n");
  for (int sequence = first_sequence; sequence < first_sequence + 5;
       ++sequence) {
    absl::StrAppend(&playlist, "#EXTINF:4,\nsegment", sequence, ".ts\n");
  }
  return playlist;
}

constexpr std::string_view kDashMpd = R"(
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="dynamic"
     availabilityStartTime="1970-01-01T00:00:00Z"
     timeShiftBufferDepth="PT20S" maxSegmentDuration="PT2S">
  <Period id="live" start="PT0S">
    <AdaptationSet id="video" contentType="video" mimeType="video/mp4">
      <Representation id="avc" bandwidth="300000" codecs="avc1.64001e">
        <SegmentTemplate timescale="1" duration="2"
                         initialization="init.mp4" media="$Number$.m4s"/>
      </Representation>
    </AdaptationSet>
  </Period>
</MPD>)";

std::vector<std::uint8_t> ReadFixture(std::string_view name) {
  std::ifstream input(absl::StrCat(LUX_LIVE_FIXTURE_DIR, "/", name),
                      std::ios::binary);
  return {std::istreambuf_iterator<char>(input),
          std::istreambuf_iterator<char>()};
}

class LiveTransport final : public penumbra::HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override {
    if (request.url == absl::StrCat(kOrigin, "live.m3u8")) {
      return playlist.Start(std::move(request), std::move(callbacks));
    }
    if (request.url == absl::StrCat(kOrigin, "init.mp4")) {
      return init.Start(std::move(request), std::move(callbacks));
    }
    if (request.url.starts_with(kOrigin) &&
        (request.url.ends_with(".ts") || request.url.ends_with(".m4s"))) {
      return media.Start(std::move(request), std::move(callbacks));
    }
    ADD_FAILURE() << "Unexpected fixture request: " << request.url;
    return absl::NotFoundError("Unexpected fixture request");
  }

  absl::Status Stop() override {
    static_cast<void>(playlist.Stop());
    static_cast<void>(init.Stop());
    return media.Stop();
  }

  std::size_t Pump() {
    const std::size_t playlist_events = playlist.Pump();
    const std::size_t init_events = init.Pump();
    return playlist_events + init_events + media.Pump();
  }

  penumbra::test::FakeHttpTransport playlist;
  penumbra::test::FakeHttpTransport init;
  penumbra::test::FakeHttpTransport media;
};

void Serve(penumbra::test::FakeHttpTransport& transport,
           penumbra::SharedBytes body) {
  ASSERT_FALSE(body.empty());
  penumbra::test::HttpScript script;
  script.chunks.push_back(
      {.data = std::move(body), .arrival_time = absl::ZeroDuration()});
  ASSERT_TRUE(transport.SetScript(std::move(script)).ok());
}

enum class Protocol { kHls, kDash };

class LiveTimelineConformance : public PlayerFixture,
                                public ::testing::WithParamInterface<Protocol> {
 protected:
  void SetUp() override {
    const bool hls = GetParam() == Protocol::kHls;
    url_ = absl::StrCat(kOrigin, hls ? "live.m3u8" : "live.mpd");
    manifest::HlsParserOptions hls_options;
    hls_options.base_uri = url_;
    auto parsed = hls ? manifest::ParseHlsPlaylist(HlsPlaylist(0), hls_options)
                      : manifest::ParseDashMpd(kDashMpd, url_);
    ASSERT_TRUE(parsed.ok()) << parsed.status();
    auto presentation =
        std::make_shared<const manifest::Presentation>(std::move(*parsed));
    if (hls) {
      const auto segment = ReadFixture("hls_sliding_0.ts");
      ASSERT_NO_FATAL_FAILURE(
          Serve(transport_->media, penumbra::SharedBytes::Copy(segment)));
      ASSERT_NO_FATAL_FAILURE(ServePlaylist(0));
    } else {
      const auto fixture = ReadFixture("fragmented_sidx.mp4");
      constexpr std::array<std::uint8_t, 4> kMoof = {'m', 'o', 'o', 'f'};
      const auto type = std::ranges::search(fixture, kMoof).begin();
      ASSERT_NE(type, fixture.end());
      const auto size = std::distance(fixture.begin(), type);
      ASSERT_GE(size, 4);
      const auto bytes = std::span(fixture);
      const auto split = static_cast<std::size_t>(size - 4);
      ASSERT_NO_FATAL_FAILURE(Serve(
          transport_->init, penumbra::SharedBytes::Copy(bytes.first(split))));
      ASSERT_NO_FATAL_FAILURE(
          Serve(transport_->media,
                penumbra::SharedBytes::Copy(bytes.subspan(split))));
    }
    source_factory_ = [this, presentation](std::string_view url) {
      pipeline::AdaptiveSourceConfig config;
      config.presentation = presentation;
      config.manifest_url = url;
      config.parse_playlist_index = manifest::ParseHlsMediaPlaylistIndex;
      config.create_hls_refresher = manifest::HlsMediaPlaylistRefresher::Create;
      config.create_dash_refresher = manifest::CreateDashMpdRefresher;
      config.transport = transport_;
      config.runner = sequence_runner_;
      config.clock = &env_.clock();
      config.wall_clock = [this] { return wall_clock_; };
      config.jitter = std::make_shared<fetch::SeededJitter>(1);
      config.settings = resolved_settings_.back();
      auto source = pipeline::AdaptiveSource::Create(std::move(config));
      EXPECT_TRUE(source.ok()) << source.status();
      return source.ok()
                 ? std::unique_ptr<pipeline::SampleSource>(std::move(*source))
                 : nullptr;
    };
    Create();
    Do([this] {
      ASSERT_FALSE(player_->settings().Set("live.target_latency_ms",
                                           std::int64_t{6000}));
      ASSERT_FALSE(player_->settings().Set("live.seek_to_live_threshold_ms",
                                           std::int64_t{1000}));
    });
  }

  void ServePlaylist(int first_sequence) {
    const std::string playlist = HlsPlaylist(first_sequence);
    const std::vector<std::uint8_t> bytes(playlist.begin(), playlist.end());
    Serve(transport_->playlist, penumbra::SharedBytes::Copy(bytes));
  }

  void DeliverResponses() {
    for (int attempt = 0; attempt < 20; ++attempt) {
      if (transport_->Pump() == 0U) {
        return;
      }
      env_.RunUntilIdle();
    }
    ADD_FAILURE() << "Fixture responses did not settle";
  }

  void CompleteSeek() {
    ASSERT_NE(Fake(), nullptr);
    Do([this] {
      for (const auto& stream : Fake()->Config().streams) {
        ASSERT_TRUE(Fake()->RequestData(stream.info.track_id, 3).ok());
      }
    });
    DeliverResponses();
    ASSERT_FALSE(Fake()->Samples().empty());
    PortState(penumbra::PlayerState::kReady);
    Do([this] { EXPECT_FALSE(player_->seeking()); });
  }

  void ExpectWindow(double start, double end) {
    Do([this, start, end] {
      const auto error = player_->error();
      ASSERT_FALSE(error.has_value()) << (error ? error->message() : "");
      EXPECT_EQ(player_->duration(), std::numeric_limits<double>::infinity());
      const auto seekable = player_->seekable();
      ASSERT_EQ(seekable.length(), 1U);
      EXPECT_DOUBLE_EQ(seekable.start(0), start);
      EXPECT_DOUBLE_EQ(seekable.end(0), end);
      ASSERT_TRUE(player_->target_latency().has_value());
      EXPECT_DOUBLE_EQ(*player_->target_latency(), kTargetLatency);
    });
  }

  std::string url_;
  std::shared_ptr<LiveTransport> transport_ = std::make_shared<LiveTransport>();
  absl::Time wall_clock_ = absl::UnixEpoch() + absl::Seconds(20);
};

TEST_P(LiveTimelineConformance, SlidingDvrWindowAndSeekToLive) {
  SetSrc(url_);
  DeliverResponses();
  ASSERT_NO_FATAL_FAILURE(ExpectWindow(0, 20));
  Do([this] {
    EXPECT_DOUBLE_EQ(player_->current_time(), 20 - kTargetLatency);
    EXPECT_TRUE(player_->is_at_live_edge());
  });

  if (GetParam() == Protocol::kHls) {
    ASSERT_NO_FATAL_FAILURE(ServePlaylist(1));
  }
  wall_clock_ += absl::Seconds(4);
  env_.FastForwardBy(absl::Seconds(4));
  DeliverResponses();
  ASSERT_NO_FATAL_FAILURE(ExpectWindow(4, 24));

  Do([this] {
    ASSERT_TRUE(player_->set_current_time(8));
    EXPECT_DOUBLE_EQ(player_->current_time(), 8);
    EXPECT_FALSE(player_->is_at_live_edge());
  });
  ASSERT_NO_FATAL_FAILURE(CompleteSeek());
  Do([this] { ASSERT_TRUE(player_->SeekToLive()); });
  ASSERT_NO_FATAL_FAILURE(CompleteSeek());
  Do([this] {
    ASSERT_FALSE(player_->error().has_value());
    EXPECT_NEAR(player_->current_time(), 24 - kTargetLatency, kSeekThreshold);
    EXPECT_TRUE(player_->is_at_live_edge());
  });
}

INSTANTIATE_TEST_SUITE_P(Protocols, LiveTimelineConformance,
                         ::testing::Values(Protocol::kHls, Protocol::kDash),
                         [](const ::testing::TestParamInfo<Protocol>& info) {
                           return info.param == Protocol::kHls ? "HLS" : "DASH";
                         });

}
}
