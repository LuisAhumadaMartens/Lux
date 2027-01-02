#include "penumbra/apple/avplayer_url_player.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreFoundation/CoreFoundation.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "fake_port.h"
#include "gtest/gtest.h"
#include "penumbra/interface/interface.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/task_runner.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"
#include "penumbra_conformance/conformance.h"
#include "penumbra_conformance/port_harness.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/test_support/test_task_environment.h"
#include "umbra/player/events.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/settings.h"

#ifndef LUX_HLS_FIXTURE_DIR
#error "LUX_HLS_FIXTURE_DIR must name the HLS fixture directory"
#endif

@interface LuxTestDateRangeCollector : NSObject <AVPlayerItemMetadataCollectorPushDelegate>
@property(nonatomic, copy) NSArray<AVDateRangeMetadataGroup*>* groups;
@end

@implementation LuxTestDateRangeCollector
- (void)metadataCollector:(AVPlayerItemMetadataCollector*)collector
    didCollectDateRangeMetadataGroups:(NSArray<AVDateRangeMetadataGroup*>*)groups
                   indexesOfNewGroups:(NSIndexSet*)added
              indexesOfModifiedGroups:(NSIndexSet*)changed {
  self.groups = groups;
}
@end

namespace penumbra::apple {
namespace {

constexpr Boolean kReturnAfterSource = 0;

using conformance::Capability;
using conformance::PortCase;
using conformance::PortHarness;

class FixtureServer {
 public:
  static std::unique_ptr<FixtureServer> Start(std::string root) {
    auto server = std::unique_ptr<FixtureServer>(new FixtureServer(std::move(root)));
    return server->Listen() ? std::move(server) : nullptr;
  }

  FixtureServer(const FixtureServer&) = delete;
  FixtureServer& operator=(const FixtureServer&) = delete;

  ~FixtureServer() {
    stopping_.store(true);
    shutdown(listen_fd_, SHUT_RDWR);
    close(listen_fd_);
    acceptor_.join();
    for (std::thread& worker : workers_) {
      worker.join();
    }
  }

  [[nodiscard]] std::string BaseUrl() const { return "http://127.0.0.1:" + std::to_string(port_); }

  void Publish(std::string target, std::string body) {
    const std::scoped_lock lock(mutex_);
    published_.insert_or_assign(std::move(target), std::move(body));
  }

  [[nodiscard]] bool WasAskedFor(std::string_view prefix) const {
    const std::scoped_lock lock(mutex_);
    return std::ranges::any_of(
        targets_, [prefix](const std::string& target) { return target.starts_with(prefix); });
  }

 private:
  explicit FixtureServer(std::string root) : root_(std::move(root)) {}

  bool Listen() {
    listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) {
      return false;
    }
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    socklen_t length = sizeof(address);
    if (bind(listen_fd_, reinterpret_cast<sockaddr*>(&address), length) != 0 ||
        listen(listen_fd_, 16) != 0 ||
        getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
      close(listen_fd_);
      return false;
    }
    port_ = ntohs(address.sin_port);
    acceptor_ = std::thread([this] { Accept(); });
    return true;
  }

  void Accept() {
    while (!stopping_.load()) {
      const int fd = accept(listen_fd_, nullptr, nullptr);
      if (fd < 0) {
        return;
      }
      timeval timeout = {.tv_sec = 0, .tv_usec = 200'000};
      setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
      const std::scoped_lock lock(mutex_);
      workers_.emplace_back([this, fd] { Serve(fd); });
    }
  }

  void Serve(int fd) {
    std::string buffer;
    std::array<char, 4096> chunk{};
    while (!stopping_.load()) {
      size_t end = buffer.find("\r\n\r\n");
      while (end == std::string::npos) {
        const ssize_t received = recv(fd, chunk.data(), chunk.size(), 0);
        if (received == 0 || (received < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
          close(fd);
          return;
        }
        if (received < 0) {
          if (stopping_.load()) {
            close(fd);
            return;
          }
          continue;
        }
        buffer.append(chunk.data(), static_cast<size_t>(received));
        end = buffer.find("\r\n\r\n");
      }
      const std::string request = buffer.substr(0, end);
      buffer.erase(0, end + 4);
      if (!Respond(fd, request)) {
        close(fd);
        return;
      }
    }
    close(fd);
  }

  bool Respond(int fd, const std::string& request) {
    const size_t first = request.find(' ');
    const size_t second = request.find(' ', first + 1);
    if (first == std::string::npos || second == std::string::npos) {
      return false;
    }
    const bool head = request.compare(0, first, "HEAD") == 0;
    const std::string target = request.substr(first + 1, second - first - 1);
    const std::string path = target.substr(0, target.find('?'));
    std::string body;
    bool published = false;
    {
      const std::scoped_lock lock(mutex_);
      targets_.push_back(target);
      if (const auto entry = published_.find(path); entry != published_.end()) {
        body = entry->second;
        published = true;
      }
    }
    bool found = published || path.find("..") == std::string::npos;
    if (found && !published) {
      std::ifstream file(root_ + path, std::ios::binary);
      found = file.good();
      if (found) {
        body.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
      }
    }
    std::string status = found ? "200 OK" : "404 Not Found";
    std::string headers;
    const size_t total = body.size();
    const size_t range = request.find("Range: bytes=");
    if (found && range != std::string::npos) {
      size_t start = std::stoul(request.substr(range + 13));
      const size_t dash = request.find('-', range + 13);
      size_t stop = total == 0 ? 0 : total - 1;
      if (dash != std::string::npos && dash + 1 < request.size() && request[dash + 1] >= '0' &&
          request[dash + 1] <= '9') {
        stop = std::min(std::stoul(request.substr(dash + 1)), stop);
      }
      start = std::min(start, total);
      body = body.substr(start, stop + 1 > start ? stop + 1 - start : 0);
      status = "206 Partial Content";
      headers += "Content-Range: bytes " + std::to_string(start) + "-" +
                 std::to_string(start + body.size() - 1) + "/" + std::to_string(total) + "\r\n";
    }
    const bool playlist = std::string_view(path).ends_with(".m3u8");
    std::string response =
        "HTTP/1.1 " + status + "\r\n" + headers + "Content-Type: " +
        (playlist ? "application/vnd.apple.mpegurl" : "application/octet-stream") +
        "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    if (!head) {
      response += body;
    }
    std::string_view pending = response;
    while (!pending.empty()) {
      const ssize_t written = send(fd, pending.data(), pending.size(), 0);
      if (written <= 0) {
        return false;
      }
      pending.remove_prefix(static_cast<size_t>(written));
    }
    return true;
  }

  std::string root_;
  int listen_fd_ = -1;
  int port_ = 0;
  std::atomic<bool> stopping_{false};
  std::thread acceptor_;
  mutable std::mutex mutex_;
  std::vector<std::thread> workers_;
  std::map<std::string, std::string> published_;
  std::vector<std::string> targets_;
};

class AvPlayerFakePort final : public test::FakePort {
 public:
  explicit AvPlayerFakePort(std::shared_ptr<ControlTaskRunner> control)
      : test::FakePort(std::move(control)) {}

  [[nodiscard]] absl::StatusOr<UrlPlayerCapabilities> GetUrlPlayerCapabilities() const override {
    return provider_.GetUrlPlayerCapabilities();
  }

  absl::StatusOr<std::unique_ptr<UrlPlayer>> CreateUrlPlayer(
      UrlPlayerConfig config, std::shared_ptr<PlayerCallbacks> callbacks) override {
    return provider_.CreateUrlPlayer(std::move(config), std::move(callbacks));
  }

 private:
  AvPlayerUrlPlayerProvider provider_;
};

class AvPlayerHarness final : public PortHarness {
 public:
  explicit AvPlayerHarness(std::shared_ptr<ControlTaskRunner> control)
      : port_(std::move(control)), server_(FixtureServer::Start(LUX_HLS_FIXTURE_DIR)) {}

  Port& UnderTest() override { return port_; }

  absl::StatusOr<conformance::UrlPlayerFixture> LoadUrlPlayerFixture() override {
    if (server_ == nullptr) {
      return absl::UnavailableError("the fixture server did not start");
    }
    return conformance::UrlPlayerFixture{.url = server_->BaseUrl() + "/master.m3u8",
                                         .unreachable_url = server_->BaseUrl() + "/missing.m3u8",
                                         .duration = MediaTime::FromMicroseconds(2'021'333),
                                         .position_tolerance = TimeDelta::FromMilliseconds(100),
                                         .interstitial_url = {}};
  }

  absl::Status AdvanceUrlPlayback(UrlPlayer& player, absl::Duration elapsed) override {
    static_cast<void>(player);
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::microseconds(absl::ToInt64Microseconds(elapsed));
    while (std::chrono::steady_clock::now() < deadline) {
      const auto remaining =
          std::chrono::duration<double>(deadline - std::chrono::steady_clock::now());
      const SInt32 result =
          CFRunLoopRunInMode(kCFRunLoopDefaultMode, remaining.count(), kReturnAfterSource);
      if (result == kCFRunLoopRunFinished) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }
    return absl::OkStatus();
  }

 private:
  AvPlayerFakePort port_;
  std::unique_ptr<FixtureServer> server_;
};

const std::vector<PortCase>& Cases() {
  static const std::vector<PortCase> cases = {{.name = "avplayer",
                                               .factory =
                                                   [](std::shared_ptr<ControlTaskRunner> control) {
                                                     return std::make_unique<AvPlayerHarness>(
                                                         std::move(control));
                                                   },
                                               .capabilities = {Capability::kUrlPlayerFixture},
                                               .capability_query_budget = absl::Milliseconds(50)}};
  return cases;
}

class CollectingCallbacks final : public PlayerCallbacks {
 public:
  absl::Status OnEvent(PlayerEvent event) override {
    const auto* changed = std::get_if<StateChanged>(&event.detail);
    if (changed != nullptr && changed->state == PlayerState::kPresenting && on_presenting_) {
      on_presenting_();
    }
    const std::scoped_lock lock(mutex_);
    events_.push_back(std::move(event));
    return absl::OkStatus();
  }

  void OnPresenting(std::function<void()> action) { on_presenting_ = std::move(action); }

  [[nodiscard]] std::vector<PlayerEvent> Events() const {
    const std::scoped_lock lock(mutex_);
    return events_;
  }

  [[nodiscard]] bool Reached(PlayerState state) const {
    for (const PlayerEvent& event : Events()) {
      const auto* changed = std::get_if<StateChanged>(&event.detail);
      if (changed != nullptr && changed->state == state) {
        return true;
      }
    }
    return false;
  }

 private:
  std::function<void()> on_presenting_;
  mutable std::mutex mutex_;
  std::vector<PlayerEvent> events_;
};

bool SpinUntil(const std::function<bool()>& done) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (std::chrono::steady_clock::now() < deadline) {
    if (done()) {
      return true;
    }
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, kReturnAfterSource);
  }
  return done();
}

template <typename Event>
umbra::player::Subscription RecordEvent(umbra::player::Player& player,
                                        std::vector<umbra::player::EventType>& events) {
  return player.AddEventListener<Event>(
      [&events](const Event&) { events.push_back(Event::kType); });
}

namespace media = umbra::player;

class AvPlayerIntegrationTest : public ::testing::Test {
 protected:
  void SetUp() override {
    server_ = FixtureServer::Start(LUX_HLS_FIXTURE_DIR);
    ASSERT_NE(server_, nullptr);
    media::PlayerOptions options;
    options.post_task = [this](std::function<void()> task, std::chrono::microseconds delay) {
      EXPECT_TRUE(runner_->PostDelayedTask(std::move(task), absl::Microseconds(delay.count())));
    };
    options.runs_on_sequence = [this] { return runner_->RunsTasksInCurrentSequence(); };
    RunOnControl([&] {
      player_ = media::internal::PlayerAccess::CreateWithPort(
          std::move(options),
          std::make_unique<AvPlayerFakePort>(std::make_shared<test::RunnerAdapter>(runner_)));
    });
    ASSERT_NE(player_, nullptr);
    RunOnControl([this] {
      ASSERT_FALSE(player_->settings().Set("playback.path", std::string("avplayer")).has_value());
    });
  }

  void TearDown() override {
    RunOnControl([this] {
      subscriptions_ = {};
      player_.reset();
    });
  }

  void RunOnControl(std::function<void()> task) {
    ASSERT_TRUE(runner_->PostTask(std::move(task)));
    environment_.RunUntilIdle();
  }

  void LoadFixture(const std::string& playlist = "/master.m3u8") {
    RunOnControl([this, &playlist] { player_->set_src(server_->BaseUrl() + playlist); });
  }

  [[nodiscard]] std::vector<std::string> TextLanguages() {
    std::vector<std::string> languages;
    RunOnControl([this, &languages] {
      const media::TextTrackList& tracks = player_->text_tracks();
      for (std::size_t index = 0; index < tracks.length(); ++index) {
        languages.push_back(tracks.item(index)->language());
      }
    });
    return languages;
  }

  [[nodiscard]] std::vector<media::TextTrackMode> SetTextMode(std::size_t changed,
                                                              media::TextTrackMode mode) {
    std::vector<media::TextTrackMode> modes;
    RunOnControl([this, &modes, changed, mode] {
      const media::TextTrackList& tracks = player_->text_tracks();
      tracks.item(changed)->set_mode(mode);
      player_->DispatchEvents();
      for (std::size_t index = 0; index < tracks.length(); ++index) {
        modes.push_back(tracks.item(index)->mode());
      }
    });
    return modes;
  }

  void Play() {
    RunOnControl([this] {
      player_->Play([this](const media::PlayResult& result) { play_result_ = result.code; });
    });
  }

  bool WaitForEvent(media::EventType event) {
    bool reached_event = false;
    SpinUntil([this, event, &reached_event] {
      bool done = false;
      RunOnControl([&] {
        player_->DispatchEvents();
        const bool has_error = player_->error().has_value();
        EXPECT_FALSE(has_error);
        reached_event = !has_error && std::ranges::find(events_, event) != events_.end();
        done = reached_event || has_error;
      });
      return done;
    });
    return reached_event;
  }

  umbra::base::TestTaskEnvironment environment_;
  std::shared_ptr<umbra::base::SequencedTaskRunner> runner_ =
      environment_.CreateSequencedTaskRunner(umbra::base::TaskPriority::kControl);
  std::unique_ptr<FixtureServer> server_;
  std::vector<media::EventType> events_;
  std::optional<media::PlayResultCode> play_result_;
  std::unique_ptr<media::Player> player_;
  std::array<media::Subscription, 7> subscriptions_;
};

TEST_F(AvPlayerIntegrationTest, PlaysHlsThroughLuxInHtmlEventOrder) {
  using media::EventType;

  RunOnControl([this] {
    subscriptions_ = {
        RecordEvent<media::LoadStartEvent>(*player_, events_),
        RecordEvent<media::LoadedMetadataEvent>(*player_, events_),
        RecordEvent<media::LoadedDataEvent>(*player_, events_),
        RecordEvent<media::CanPlayEvent>(*player_, events_),
        RecordEvent<media::PlayEvent>(*player_, events_),
        RecordEvent<media::PlayingEvent>(*player_, events_),
        RecordEvent<media::EndedEvent>(*player_, events_),
    };
  });
  LoadFixture();
  ASSERT_TRUE(WaitForEvent(EventType::kCanPlay));
  Play();
  ASSERT_TRUE(WaitForEvent(EventType::kEnded));
  RunOnControl([this] { EXPECT_TRUE(player_->ended()); });
  EXPECT_EQ(play_result_, media::PlayResultCode::kOk);
  const std::vector expected{EventType::kLoadStart,  EventType::kLoadedMetadata,
                             EventType::kLoadedData, EventType::kCanPlay,
                             EventType::kPlay,       EventType::kPlaying,
                             EventType::kEnded};
  EXPECT_EQ(events_, expected);
}

TEST_F(AvPlayerIntegrationTest, ListsTheStreamsSubtitlesAsTextTracks) {
  using media::EventType;
  using media::TextTrackMode;

  std::vector<umbra::base::ErrorCode> warnings;
  RunOnControl([this, &warnings] {
    subscriptions_[0] = RecordEvent<media::CanPlayEvent>(*player_, events_);
    subscriptions_[1] = player_->AddEventListener<media::WarningEvent>(
        [&warnings](const media::WarningEvent& event) { warnings.push_back(event.detail.code); });
  });
  LoadFixture("/master_subtitles.m3u8");
  ASSERT_TRUE(WaitForEvent(EventType::kCanPlay));
  ASSERT_EQ(TextLanguages(), (std::vector<std::string>{"en", "es"}));
  EXPECT_EQ(SetTextMode(1, TextTrackMode::kShowing),
            (std::vector<TextTrackMode>{TextTrackMode::kDisabled, TextTrackMode::kShowing}));
  EXPECT_EQ(SetTextMode(1, TextTrackMode::kDisabled),
            (std::vector<TextTrackMode>{TextTrackMode::kDisabled, TextTrackMode::kDisabled}));
  EXPECT_TRUE(warnings.empty());
}

class AvPlayerUrlPlayerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    server_ = FixtureServer::Start(LUX_HLS_FIXTURE_DIR);
    ASSERT_NE(server_, nullptr);
    Publish();
    callbacks_ = std::make_shared<CollectingCallbacks>();
    UrlPlayerConfig config;
    config.url = server_->BaseUrl() + Playlist();
    config.playback_rate = 0.0;
    auto created = provider_.CreateUrlPlayer(config, callbacks_);
    ASSERT_TRUE(created.ok()) << created.status();
    player_ = std::move(*created);
    ASSERT_TRUE(SpinUntil([this] { return callbacks_->Reached(PlayerState::kReady); }));
  }

  void TearDown() override {
    if (player_ != nullptr) {
      EXPECT_TRUE(player_->Stop().ok());
    }
  }

  virtual void Publish() {}
  [[nodiscard]] virtual std::string Playlist() const { return "/master.m3u8"; }

  std::unique_ptr<FixtureServer> server_;
  AvPlayerUrlPlayerProvider provider_;
  std::shared_ptr<CollectingCallbacks> callbacks_;
  std::unique_ptr<UrlPlayer> player_;
};

TEST_F(AvPlayerUrlPlayerTest, TheDescriptionListsTheAlternateAudioWithOneSelection) {
  const auto description = player_->GetMediaDescription();
  ASSERT_TRUE(description.ok()) << description.status();
  ASSERT_EQ(description->audio_tracks.size(), 2U);
  EXPECT_EQ(description->audio_tracks[0].id, "audio-0");
  EXPECT_EQ(description->audio_tracks[1].id, "audio-1");
  EXPECT_EQ(description->audio_tracks[0].language, "en");
  EXPECT_EQ(description->audio_tracks[1].language, "es");
  EXPECT_NE(description->audio_tracks[0].selected, description->audio_tracks[1].selected);
  EXPECT_GT(description->video_width, 0);
  EXPECT_GT(description->video_height, 0);
  EXPECT_FALSE(description->live);
}

class AvPlayerSubtitleTest : public AvPlayerUrlPlayerTest {
 protected:
  [[nodiscard]] std::string Playlist() const override { return "/master_subtitles.m3u8"; }

  [[nodiscard]] std::vector<bool> Selected() const {
    std::vector<bool> selected;
    const auto description = player_->GetMediaDescription();
    EXPECT_TRUE(description.ok()) << description.status();
    if (description.ok()) {
      for (const UrlTrack& track : description->text_tracks) {
        selected.push_back(track.selected);
      }
    }
    return selected;
  }
};

TEST_F(AvPlayerSubtitleTest, SelectingAndClearingASubtitleTrackReachesThePlatform) {
  const auto description = player_->GetMediaDescription();
  ASSERT_TRUE(description.ok()) << description.status();
  ASSERT_EQ(description->text_tracks.size(), 2U);
  ASSERT_TRUE(player_->SelectTextTrack(description->text_tracks[1].id).ok());
  EXPECT_TRUE(SpinUntil([this] { return Selected() == std::vector<bool>{false, true}; }));
  ASSERT_TRUE(player_->SelectTextTrack("").ok());
  EXPECT_TRUE(SpinUntil([this] { return Selected() == std::vector<bool>{false, false}; }));
}

class AvPlayerInterstitialTest : public AvPlayerUrlPlayerTest {
 protected:
  static std::string Break(const std::string& id, const std::string& start,
                           const std::string& asset) {
    return R"(#EXT-X-DATERANGE:ID=")" + id +
           R"(",CLASS="com.apple.hls.interstitial",START-DATE="2026-01-01T00:00:)" + start +
           R"(Z",DURATION=2.0,X-ASSET-URI=")" + asset + R"(",X-RESUME-OFFSET=0)" + "\n";
  }

  void Publish() override {
    server_->Publish("/interstitial.m3u8", R"(#EXTM3U
#EXT-X-VERSION:7
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aud",NAME="English",DEFAULT=YES,URI="audio_en/index.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=100000,CODECS="avc1.42C00C,mp4a.40.2",AUDIO="aud"
primary.m3u8
)");
    server_->Publish("/video_high/ad.m3u8", R"(#EXTM3U
#EXT-X-VERSION:7
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aud",NAME="English",DEFAULT=YES,URI="../audio_en/index.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=200000,CODECS="avc1.42C00C,mp4a.40.2",AUDIO="aud"
index.m3u8
)");
    const std::string asset = server_->BaseUrl() + "/video_high/ad.m3u8";
    server_->Publish("/primary.m3u8",
                     "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:2\n"
                     "#EXT-X-PLAYLIST-TYPE:VOD\n"
                     "#EXT-X-PROGRAM-DATE-TIME:2026-01-01T00:00:00.000Z\n" +
                         Break("pre-roll", "00.000", asset) + Break("mid-roll", "01.000", asset) +
                         "#EXT-X-MAP:URI=\"video_low/init.mp4\"\n"
                         "#EXTINF:2.000000,\nvideo_low/seg_0.m4s\n#EXT-X-ENDLIST\n");
  }

  [[nodiscard]] std::string Playlist() const override { return "/interstitial.m3u8"; }
};

TEST_F(AvPlayerInterstitialTest, APlainPlatformPlayerSchedulesBreaksAndRequestsTheAsset) {
  NSString* const address =
      [NSString stringWithUTF8String:(server_->BaseUrl() + Playlist()).c_str()];
  ASSERT_TRUE(address != nil);
  NSURL* const url = [NSURL URLWithString:address];
  ASSERT_TRUE(url != nil);
  AVPlayer* const platform = [AVPlayer playerWithURL:url];
  AVPlayerInterstitialEventMonitor* const monitor =
      [AVPlayerInterstitialEventMonitor interstitialEventMonitorWithPrimaryPlayer:platform];
  AVPlayerLayer* const layer = [AVPlayerLayer playerLayerWithPlayer:platform];
  layer.frame = CGRectMake(0, 0, 160, 90);
  [platform play];

  EXPECT_TRUE(SpinUntil([this, monitor] {
    return monitor.events.count == 2 && server_->WasAskedFor("/video_high/");
  }));
  [platform pause];
  layer.player = nil;
  [platform replaceCurrentItemWithPlayerItem:nil];
}

TEST_F(AvPlayerInterstitialTest, TheStreamsBreaksAreWithheldToTheEndOfThePrimaryContent) {
  auto* concrete = dynamic_cast<AvPlayerUrlPlayer*>(player_.get());
  ASSERT_NE(concrete, nullptr);
  auto* const layer = (__bridge AVPlayerLayer*)concrete->VideoLayer();
  AVPlayer* const provided = layer.player;
  ASSERT_TRUE(provided != nil);
  AVPlayerInterstitialEventMonitor* const monitor =
      [AVPlayerInterstitialEventMonitor interstitialEventMonitorWithPrimaryPlayer:provided];
  bool presented = false;

  ASSERT_TRUE(player_->SetPlaybackRate(1.0).ok());
  ASSERT_TRUE(SpinUntil([this, monitor, &presented] {
    presented =
        presented || monitor.currentEvent != nil || monitor.interstitialPlayer.currentItem != nil;
    const auto description = player_->GetMediaDescription();
    if (description.ok()) {
      EXPECT_TRUE(description->interstitials.empty());
      EXPECT_FALSE(description->active_interstitial_id.has_value());
      EXPECT_TRUE(description->interstitial_time.is_unknown());
    }
    return callbacks_->Reached(PlayerState::kEndOfStream);
  }));

  EXPECT_FALSE(presented);
  EXPECT_EQ(monitor.events.count, 0U);
  EXPECT_FALSE(server_->WasAskedFor("/video_high/"));
}

TEST_F(AvPlayerInterstitialTest, ACollectedBreakCanBeScheduledAfterItsMetadataHasBeenRead) {
  NSString* const address =
      [NSString stringWithUTF8String:(server_->BaseUrl() + Playlist()).c_str()];
  ASSERT_TRUE(address != nil);
  NSURL* const url = [NSURL URLWithString:address];
  ASSERT_TRUE(url != nil);
  AVPlayerItem* const item = [AVPlayerItem playerItemWithURL:url];
  item.automaticallyHandlesInterstitialEvents = NO;
  AVPlayerItemMetadataCollector* const collector = [[AVPlayerItemMetadataCollector alloc]
      initWithIdentifiers:nil
        classifyingLabels:@[ @"com.apple.hls.interstitial" ]];
  LuxTestDateRangeCollector* const delegate = [[LuxTestDateRangeCollector alloc] init];
  [collector setDelegate:delegate queue:dispatch_get_main_queue()];
  [item addMediaDataCollector:collector];
  AVPlayer* const platform = [AVPlayer playerWithPlayerItem:item];
  AVPlayerInterstitialEventController* const controller =
      [AVPlayerInterstitialEventController interstitialEventControllerWithPrimaryPlayer:platform];

  ASSERT_TRUE(SpinUntil([delegate] { return delegate.groups.count == 2; }))
      << "date ranges: " << delegate.groups.count << ", item status: " << item.status;
  NSMutableDictionary<NSString*, AVDateRangeMetadataGroup*>* const groups =
      [[NSMutableDictionary alloc] init];
  NSArray<AVDateRangeMetadataGroup*>* const collected = delegate.groups;
  for (NSUInteger i = 0; i < collected.count; ++i) {
    AVDateRangeMetadataGroup* const group = collected[i];
    ASSERT_TRUE(group.uniqueID != nil);
    groups[group.uniqueID] = group;
  }
  AVDateRangeMetadataGroup* const pre = groups[@"pre-roll"];
  AVDateRangeMetadataGroup* const mid = groups[@"mid-roll"];
  ASSERT_TRUE(pre != nil && mid != nil);
  EXPECT_DOUBLE_EQ([mid.startDate timeIntervalSinceDate:pre.startDate], 1.0);
  EXPECT_DOUBLE_EQ([mid.endDate timeIntervalSinceDate:mid.startDate], 2.0);
  NSArray<AVMetadataItem*>* const assets =
      [AVMetadataItem metadataItemsFromArray:mid.items
                                     withKey:@"X-ASSET-URI"
                                    keySpace:AVMetadataKeySpaceHLSDateRange];
  ASSERT_EQ(assets.count, 1U);
  NSString* const asset =
      [NSString stringWithUTF8String:(server_->BaseUrl() + "/video_high/ad.m3u8").c_str()];
  ASSERT_TRUE(asset != nil);
  NSString* const collected_asset = assets.firstObject.stringValue;
  ASSERT_TRUE(collected_asset != nil);
  ASSERT_TRUE([collected_asset isEqualToString:asset]);
  EXPECT_EQ(controller.events.count, 0U);
  ASSERT_FALSE(server_->WasAskedFor("/video_high/"));
  NSURL* const asset_url = [NSURL URLWithString:collected_asset];
  ASSERT_TRUE(asset_url != nil);
  NSString* const identifier = mid.uniqueID;
  ASSERT_TRUE(identifier != nil);
  AVPlayerInterstitialEvent* const event =
      [AVPlayerInterstitialEvent interstitialEventWithPrimaryItem:item date:mid.startDate];
  event.identifier = identifier;
  event.templateItems = @[ [AVPlayerItem playerItemWithURL:asset_url] ];
  event.resumptionOffset = kCMTimeZero;
  controller.events = @[ event ];
  AVPlayerLayer* const layer = [AVPlayerLayer playerLayerWithPlayer:platform];
  layer.frame = CGRectMake(0, 0, 160, 90);
  [platform play];
  EXPECT_TRUE(SpinUntil([this, controller, identifier] {
    return [controller.currentEvent.identifier isEqualToString:identifier] &&
           CMTimeGetSeconds(controller.interstitialPlayer.currentTime) > 0 &&
           server_->WasAskedFor("/video_high/seg_0.m4s");
  }));
  [platform pause];
  layer.player = nil;
  [platform replaceCurrentItemWithPlayerItem:nil];
}

TEST_F(AvPlayerUrlPlayerTest, MalformedOrUnknownTrackIdentifiersAreNotFound) {
  for (const char* id :
       {"audio-", "audio-2", "audio-x", "audio-0x", "text-0", "audio-9999999", "x"}) {
    EXPECT_EQ(player_->SelectAudioTrack(id).code(), absl::StatusCode::kNotFound) << id;
  }
  EXPECT_EQ(player_->SelectTextTrack("text-99").code(), absl::StatusCode::kNotFound);
  EXPECT_EQ(player_->SelectTextTrack("audio-0").code(), absl::StatusCode::kNotFound);
}

TEST_F(AvPlayerUrlPlayerTest, PresentingIsReportedOnlyOnceTheClockHasMoved) {
  const auto held = player_->GetSnapshot();
  ASSERT_TRUE(held.ok()) << held.status();
  std::optional<MediaTime> at_presenting;
  callbacks_->OnPresenting([this, &at_presenting] {
    const auto snapshot = player_->GetSnapshot();
    if (snapshot.ok()) {
      at_presenting = snapshot->media_time;
    }
  });
  ASSERT_TRUE(player_->SetPlaybackRate(1.0).ok());
  ASSERT_TRUE(SpinUntil([this] { return callbacks_->Reached(PlayerState::kPresenting); }));
  ASSERT_TRUE(at_presenting.has_value());
  EXPECT_GT(*at_presenting, held->media_time);
}

TEST_F(AvPlayerUrlPlayerTest, BoundsDriveTheVideoLayer) {
  auto* concrete = dynamic_cast<AvPlayerUrlPlayer*>(player_.get());
  ASSERT_NE(concrete, nullptr);
  ASSERT_NE(concrete->VideoLayer(), nullptr);
  auto* const layer = (__bridge AVPlayerLayer*)concrete->VideoLayer();
  EXPECT_TRUE(layer.hidden);
  ASSERT_TRUE(
      player_->SetBounds({.x = 10, .y = 20, .width = 320, .height = 180, .z_order = 3}).ok());
  EXPECT_FALSE(layer.hidden);
  EXPECT_EQ(layer.frame.origin.x, 10);
  EXPECT_EQ(layer.frame.origin.y, 20);
  EXPECT_EQ(layer.frame.size.width, 320);
  EXPECT_EQ(layer.frame.size.height, 180);
  EXPECT_EQ(layer.zPosition, 3);
  ASSERT_TRUE(player_->SetBounds({.x = 0, .y = 0, .width = 0, .height = 0, .z_order = 0}).ok());
  EXPECT_TRUE(layer.hidden);
}

TEST_F(AvPlayerUrlPlayerTest, CallsAfterStopFailExceptStop) {
  ASSERT_TRUE(player_->Stop().ok());
  EXPECT_EQ(player_->Seek(2, MediaTime::Zero()).code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(player_->SetPlaybackRate(1.0).code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(player_->SetVolume(0.5).code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_EQ(player_->GetSnapshot().status().code(), absl::StatusCode::kFailedPrecondition);
  EXPECT_TRUE(player_->Stop().ok());
}

TEST_F(AvPlayerUrlPlayerTest, TheDescriptionIsUnavailableBeforeTheFirstLoad) {
  AvPlayerUrlPlayerProvider other;
  UrlPlayerConfig config;
  config.url = server_->BaseUrl() + "/master.m3u8";
  config.playback_rate = 0.0;
  auto created = other.CreateUrlPlayer(config, std::make_shared<CollectingCallbacks>());
  ASSERT_TRUE(created.ok());
  EXPECT_EQ((*created)->GetMediaDescription().status().code(), absl::StatusCode::kUnavailable);
  EXPECT_TRUE((*created)->Stop().ok());
}

TEST(AvPlayerUrlPlayerProviderTest, DeclaresHlsWithTheFeaturesItImplements) {
  const AvPlayerUrlPlayerProvider provider;
  const auto capabilities = provider.GetUrlPlayerCapabilities();
  ASSERT_TRUE(capabilities.ok());
  EXPECT_TRUE(capabilities->supported);
  EXPECT_TRUE(capabilities->protocols.hls);
  EXPECT_TRUE(capabilities->features.audio_selection);
  EXPECT_TRUE(capabilities->features.text_selection);
  EXPECT_TRUE(capabilities->features.video_ceiling);
  EXPECT_TRUE(capabilities->features.pitch_control);
  EXPECT_TRUE(capabilities->features.fast_seek);
  EXPECT_TRUE(capabilities->features.wall_clock);
  EXPECT_FALSE(capabilities->features.external_playback);
  EXPECT_FALSE(capabilities->features.interstitials);
  EXPECT_EQ(capabilities->max_players, 2U);
}

TEST(AvPlayerUrlPlayerProviderTest, AnUnparsableUrlIsRejected) {
  AvPlayerUrlPlayerProvider provider;
  UrlPlayerConfig config;
  config.url = "http://exa mple.invalid/ a b";
  const auto created = provider.CreateUrlPlayer(config, std::make_shared<CollectingCallbacks>());
  EXPECT_EQ(created.status().code(), absl::StatusCode::kInvalidArgument);
}

TEST(AvPlayerUrlPlayerProviderTest, ARequestForUndeclaredInterstitialsIsRejected) {
  AvPlayerUrlPlayerProvider provider;
  UrlPlayerConfig config;
  config.url = "https://example.invalid/interstitials.m3u8";
  config.present_interstitials = true;
  const auto created = provider.CreateUrlPlayer(config, std::make_shared<CollectingCallbacks>());
  EXPECT_EQ(created.status().code(), absl::StatusCode::kUnimplemented);
}

}
}

namespace penumbra::conformance {
LUX_PORT_CONFORMANCE_INSTANTIATE_ONE(UrlPlayerConformance, AvPlayer, penumbra::apple::Cases());

#define LUX_ALLOW_UNINSTANTIATED_SUITE(suite, ...) \
  GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(suite);

LUX_PORT_CONFORMANCE_SUITES(LUX_ALLOW_UNINSTANTIATED_SUITE)

#undef LUX_ALLOW_UNINSTANTIATED_SUITE
}
