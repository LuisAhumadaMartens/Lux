#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "fake_network.h"
#include "gtest/gtest.h"
#include "penumbra/interface/http_transport.h"
#include "player_fixture.h"
#include "umbra/base/error_catalogue.h"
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

constexpr absl::Duration kStep = absl::Milliseconds(250);
constexpr int kMaxSteps = 40;

class NotFoundTransport final : public penumbra::HttpTransport {
 public:
  absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>> Start(
      penumbra::HttpRequest request,
      std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) override {
    penumbra::test::HttpScript script;
    script.request_start = timeline_end_;
    script.response_start = timeline_end_ + absl::Milliseconds(1);
    script.completion = timeline_end_ + absl::Milliseconds(2);
    timeline_end_ = script.completion;
    script.status = 404;
    urls_.push_back(request.url);
    auto transport = std::make_shared<penumbra::test::FakeHttpTransport>();
    if (absl::Status status = transport->SetScript(std::move(script));
        !status.ok()) {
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

  [[nodiscard]] const std::vector<std::string>& Urls() const { return urls_; }

 private:
  std::vector<std::string> urls_;
  absl::Duration timeline_end_ = absl::ZeroDuration();
  std::vector<std::shared_ptr<penumbra::test::FakeHttpTransport>> transports_;
};

class ManifestNotFoundPlayerTest : public PlayerFixture {
 protected:
  std::optional<MediaError> LoadAndFail(const std::string& url) {
    transport_ = std::make_shared<NotFoundTransport>();
    redactor_ = std::make_shared<const base::UrlRedactor>();
    const auto& redactor = redactor_;
    auto provider =
        source::HttpByteStreamProvider::Create({.transport = transport_,
                                                .runner = sequence_runner_,
                                                .redactor = redactor,
                                                .credentials = nullptr,
                                                .observer = nullptr,
                                                .clock = &env_.clock()},
                                               {});
    EXPECT_TRUE(provider.ok()) << provider.status();
    if (!provider.ok()) {
      return std::nullopt;
    }
    auto registry = std::make_shared<source::SchemeRegistry>();
    EXPECT_TRUE(registry->RegisterByteStream(*provider).ok());
    router_ = internal::CreateSourceResolver(
        std::make_shared<source::SourceResolver>(registry, redactor),
        sequence_runner_, transport_, redactor);
    source_factory_ = [this](std::string_view source_url) {
      internal::TextTrackRoutingOptions text_options;
      text_options.cue_memory_budget_bytes = std::size_t{1024} * 1024;
      return router_(source_url, nullptr, text_options, {}, false, {},
                     manifest::kDefaultDashMpdMaxBytes,
                     resolved_settings_.back());
    };
    Create();
    Do([this] {
      errors_ = player_->AddEventListener<ErrorEvent>(
          [this](const ErrorEvent&) { ++error_events_; });
    });
    SetSrc(url);
    std::optional<MediaError> error;
    for (int step = 0; step < kMaxSteps && !error.has_value(); ++step) {
      transport_->Pump();
      env_.RunUntilIdle();
      Dispatch();
      env_.FastForwardBy(kStep);
      Do([this, &error] { error = player_->error(); });
    }
    return error;
  }

  std::shared_ptr<const base::UrlRedactor> redactor_;
  std::shared_ptr<NotFoundTransport> transport_;
  internal::SourceResolverCallback router_;
  Subscription errors_;
  int error_events_ = 0;
};

TEST_F(ManifestNotFoundPlayerTest, AMissingHlsPlaylistIsANetworkError) {
  const std::string url = "https://origin.example/live/master.m3u8";
  const std::optional<MediaError> error = LoadAndFail(url);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->code(), MediaErrorCode::kNetwork);
  EXPECT_EQ(error->detail().code, base::ErrorCode::kNetworkRequestFailed);
  EXPECT_EQ(error->detail().context.at("url"), redactor_->RedactUrl(url));
  EXPECT_EQ(error->detail().context.at("http_status"), "404");
  EXPECT_EQ(error->detail().context.at("resource"), "manifest");
  EXPECT_EQ(error_events_, 1);
  ASSERT_FALSE(transport_->Urls().empty());
  EXPECT_EQ(transport_->Urls().front(), url);
}

TEST_F(ManifestNotFoundPlayerTest, AMissingDashMpdIsANetworkError) {
  const std::string url = "https://origin.example/vod/manifest.mpd";
  const std::optional<MediaError> error = LoadAndFail(url);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->code(), MediaErrorCode::kNetwork);
  EXPECT_EQ(error->detail().code, base::ErrorCode::kNetworkRequestFailed);
  EXPECT_EQ(error->detail().context.at("url"), redactor_->RedactUrl(url));
  EXPECT_EQ(error->detail().context.at("http_status"), "404");
  EXPECT_EQ(error->detail().context.at("resource"), "manifest");
  EXPECT_EQ(error_events_, 1);
}

TEST_F(ManifestNotFoundPlayerTest, AMissingProgressiveFileKeepsItsMapping) {
  const std::string url = "https://origin.example/vod/movie.mp4";
  const std::optional<MediaError> error = LoadAndFail(url);
  ASSERT_TRUE(error.has_value());
  EXPECT_EQ(error->code(), MediaErrorCode::kSrcNotSupported);
  EXPECT_EQ(error->detail().code, base::ErrorCode::kSourceNotFound);
  EXPECT_EQ(error->detail().context.at("http_status"), "404");
  EXPECT_FALSE(error->detail().context.contains("resource"));
}

}
}
