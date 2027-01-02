#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/default_port.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port.h"
#include "penumbra/interface/stream_provider.h"
#include "penumbra/interface/task_runner.h"
#include "umbra/abr/bandwidth_estimator.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/url_redactor.h"
#include "umbra/pipeline/cmcd_options.h"
#include "umbra/pipeline/fallback_source.h"
#include "umbra/player/default_player.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "umbra/player/source_router.h"
#include "umbra/player/text_track.h"
#include "umbra/settings/store.h"
#include "umbra/source/idle_read_guard.h"
#include "umbra/source/scheme_registry.h"
#include "umbra/source/source_resolver.h"

namespace umbra::player {
namespace {

#if !defined(LUX_DEFAULT_DESKTOP_PORT) && !defined(LUX_DEFAULT_APPLE_PORT) && \
    !defined(LUX_DEFAULT_ANDROID_PORT) && !defined(LUX_DEFAULT_WEB_PORT)
class UnavailableFactory final : public penumbra::PlayerFactory {
 public:
  [[nodiscard]] absl::StatusOr<penumbra::PortLimits> GetLimits()
      const override {
    return absl::UnimplementedError("no Penumbra port is linked");
  }
  absl::StatusOr<std::unique_ptr<penumbra::Player>> CreatePlayer(
      [[maybe_unused]] penumbra::PlayerConfig config,
      [[maybe_unused]] std::shared_ptr<penumbra::PlayerCallbacks> callbacks)
      override {
    return absl::UnimplementedError("no Penumbra port is linked");
  }
};
#endif

class PostedRunner final : public penumbra::ControlTaskRunner,
                           public base::SequencedTaskRunner {
 public:
  explicit PostedRunner(PlayerOptions options)
      : post_(std::move(options.post_task)),
        on_sequence_(std::move(options.runs_on_sequence)) {}

  absl::Status PostTask(penumbra::ControlTaskRunner::Task task,
                        absl::Duration delay) override {
    auto shared =
        std::make_shared<penumbra::ControlTaskRunner::Task>(std::move(task));
    post_([shared = std::move(shared)] { std::move (*shared)(); },
          absl::ToChronoMicroseconds(delay));
    return absl::OkStatus();
  }

 protected:
  bool DoPostTask(base::TaskRunner::Task task, absl::Duration delay,
                  [[maybe_unused]] std::source_location posted_from) override {
    auto shared = std::make_shared<base::TaskRunner::Task>(std::move(task));
    post_([shared = std::move(shared)] { std::move (*shared)(); },
          absl::ToChronoMicroseconds(delay));
    return true;
  }

  [[nodiscard]] bool RunsTasksInCurrentSequence() const override {
    return !on_sequence_ || on_sequence_();
  }

 private:
  std::function<void(std::function<void()>, std::chrono::microseconds)> post_;
  std::function<bool()> on_sequence_;
};

}

std::unique_ptr<Player> Player::Create(PlayerOptions options) {
  return internal::CreateDefaultPlayer(std::move(options), {});
}

}

namespace umbra::player::internal {

namespace {

class GuardedCatalogue final : public penumbra::StreamProviderCatalogue {
 public:
  GuardedCatalogue(const penumbra::StreamProviderCatalogue& catalogue,
                   std::shared_ptr<source::IdleReadGuard> idle_read)
      : catalogue_(&catalogue), idle_read_(std::move(idle_read)) {}

  [[nodiscard]] std::vector<std::shared_ptr<penumbra::ByteStreamProvider>>
  ByteStreamProviders() const override {
    std::vector<std::shared_ptr<penumbra::ByteStreamProvider>> providers =
        catalogue_->ByteStreamProviders();
    for (std::shared_ptr<penumbra::ByteStreamProvider>& provider : providers) {
      provider = idle_read_->Wrap(std::move(provider));
    }
    return providers;
  }

  [[nodiscard]] std::vector<std::shared_ptr<penumbra::ElementaryStreamProvider>>
  ElementaryStreamProviders() const override {
    return catalogue_->ElementaryStreamProviders();
  }

 private:
  const penumbra::StreamProviderCatalogue* catalogue_;
  std::shared_ptr<source::IdleReadGuard> idle_read_;
};

SourceResolverCallback WithLoadTimeouts(
    std::shared_ptr<source::IdleReadGuard> idle_read,
    SourceResolverCallback resolve) {
  return [idle_read = std::move(idle_read), resolve = std::move(resolve)](
             std::string_view url, TextTrackList* text_tracks,
             TextTrackRoutingOptions text_options,
             const std::vector<std::string>& preferred_languages,
             bool prefer_descriptions, const pipeline::CmcdOptions& cmcd,
             std::size_t max_mpd_bytes,
             const std::optional<settings::Snapshot>& load_settings) {
    if (load_settings.has_value()) {
      static_cast<void>(idle_read->SetTimeouts(
          source::IdleReadTimeoutsFromSettings(*load_settings)));
    }
    return resolve(url, text_tracks, std::move(text_options),
                   preferred_languages, prefer_descriptions, cmcd,
                   max_mpd_bytes, load_settings);
  };
}

}

std::unique_ptr<Player> PlayerAccess::CreateWithPort(
    PlayerOptions options, std::unique_ptr<penumbra::Port> created_port,
    std::function<absl::Time()> wall_clock) {
  if (!options.post_task || created_port == nullptr) {
    return nullptr;
  }
  auto control = std::make_shared<PostedRunner>(options);
  auto port = std::shared_ptr<penumbra::Port>(std::move(created_port));
  if (!port->SetControlTaskRunner(control).ok()) {
    return nullptr;
  }
  PlayerDependencies dependencies;
  dependencies.port = port;
  dependencies.factory = std::shared_ptr<penumbra::PlayerFactory>(
      port, static_cast<penumbra::PlayerFactory*>(port.get()));
  dependencies.capabilities = std::shared_ptr<penumbra::CapabilityProvider>(
      port, static_cast<penumbra::CapabilityProvider*>(port.get()));
  auto idle_read = source::IdleReadGuard::Create(
      std::static_pointer_cast<base::SequencedTaskRunner>(control));
  if (!idle_read.ok()) {
    return nullptr;
  }
  auto registry = std::make_shared<source::SchemeRegistry>();
  if (!registry->RegisterFrom(GuardedCatalogue(*port, *idle_read)).ok()) {
    return nullptr;
  }
  auto http = port->GetHttpTransport();
  if (!http.ok()) {
    return nullptr;
  }
  auto redactor = std::make_shared<base::UrlRedactor>();
  auto source_resolver =
      std::make_shared<source::SourceResolver>(registry, redactor);
  auto text_track_loader = internal::CreateTextTrackUrlLoader(
      source_resolver,
      std::static_pointer_cast<base::SequencedTaskRunner>(control), redactor);
  std::shared_ptr<abr::BandwidthEstimator> bandwidth =
      abr::CreateBandwidthEstimator();
  dependencies.bandwidth_estimate = [bandwidth] {
    const auto estimate = bandwidth->GetEstimate();
    return internal::PlayerBandwidthEstimate{
        .bits_per_second =
            estimate.bandwidth_bps > 0
                ? static_cast<std::uint64_t>(estimate.bandwidth_bps)
                : std::uint64_t{0},
        .measured = estimate.has_samples};
  };
  dependencies.resolve_source = WithLoadTimeouts(
      *idle_read,
      internal::CreateSourceResolver(
          source_resolver,
          std::static_pointer_cast<base::SequencedTaskRunner>(control),
          (*idle_read)->Wrap(std::move(*http)), redactor, text_track_loader,
          dependencies.capabilities, std::move(bandwidth),
          port->GetCryptoProvider(),
          pipeline::CreateFallbackSlot(
              port,
              std::static_pointer_cast<base::SequencedTaskRunner>(control),
              dependencies.capabilities),
          std::move(wall_clock)));
  dependencies.load_text_track = std::move(text_track_loader);
  return PlayerAccess::Create(std::move(options), std::move(control),
                              std::move(dependencies));
}

std::unique_ptr<Player> CreateDefaultPlayer(PlayerOptions options,
                                            penumbra::PortServices services) {
  if (!options.post_task ||
      (options.ca_bundle_path.has_value() && options.ca_bundle_path->empty())) {
    return nullptr;
  }
#if defined(LUX_DEFAULT_DESKTOP_PORT) || defined(LUX_DEFAULT_APPLE_PORT) || \
    defined(LUX_DEFAULT_ANDROID_PORT) || defined(LUX_DEFAULT_WEB_PORT)
  auto created = penumbra::CreateDefaultPort(
      options.headless, options.ca_bundle_path,
      penumbra::DisplayBox{.width = options.headless_display_width,
                           .height = options.headless_display_height},
      std::move(services));
  if (!created.ok()) {
    return nullptr;
  }
  return PlayerAccess::CreateWithPort(std::move(options), std::move(*created));
#else
  if (options.ca_bundle_path.has_value() ||
      services.http_transport != nullptr) {
    return nullptr;
  }
  auto control = std::make_shared<PostedRunner>(options);
  PlayerDependencies dependencies;
  dependencies.factory = std::make_shared<UnavailableFactory>();
  return PlayerAccess::Create(std::move(options), std::move(control),
                              std::move(dependencies));
#endif
}

}
