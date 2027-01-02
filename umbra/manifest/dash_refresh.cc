#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/cord.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "umbra/base/task_runner.h"
#include "umbra/manifest/dash_live.h"
#include "umbra/manifest/dash_mpd_parser.h"
#include "umbra/manifest/manifest_error.h"
#include "umbra/manifest/presentation.h"
#include "umbra/manifest/refresh.h"
#include "umbra/source/cmcd.h"

namespace umbra::manifest {
namespace {

class DashMpdRefresher final : public PresentationRefresher {
 public:
  explicit DashMpdRefresher(DashMpdRefresherConfig config);
  ~DashMpdRefresher() override;
  DashMpdRefresher(const DashMpdRefresher&) = delete;
  DashMpdRefresher& operator=(const DashMpdRefresher&) = delete;
  void Start() override;
  void Stop() override;

 private:
  class Impl;
  std::shared_ptr<Impl> impl_;
};

class DashMpdRefresher::Impl final
    : public std::enable_shared_from_this<DashMpdRefresher::Impl> {
 public:
  class Receiver final : public penumbra::HttpTransportCallbacks {
   public:
    Receiver(std::weak_ptr<Impl> owner, std::uint64_t generation)
        : owner_(std::move(owner)), generation_(generation) {}

    absl::Status OnResponse(penumbra::HttpResponseHead head) override {
      if (const std::shared_ptr<Impl> owner = owner_.lock()) {
        const std::uint64_t generation = generation_;
        owner->Post([owner, generation, head = std::move(head)] {
          owner->Response(generation, head);
        });
      }
      return absl::OkStatus();
    }

    absl::Status OnChunk(penumbra::HttpChunk chunk) override {
      if (const std::shared_ptr<Impl> owner = owner_.lock()) {
        const std::uint64_t generation = generation_;
        owner->Post([owner, generation, chunk = std::move(chunk)] {
          owner->Chunk(generation, chunk);
        });
      }
      return absl::OkStatus();
    }

    absl::Status OnComplete(penumbra::HttpMetrics metrics) override {
      if (const std::shared_ptr<Impl> owner = owner_.lock()) {
        const std::uint64_t generation = generation_;
        owner->Post(
            [owner, generation, metrics = std::move(metrics)]() mutable {
              owner->Complete(generation, std::move(metrics));
            });
      }
      return absl::OkStatus();
    }

    absl::Status OnError(absl::Status error) override {
      if (const std::shared_ptr<Impl> owner = owner_.lock()) {
        const std::uint64_t generation = generation_;
        owner->Post([owner, generation, error = std::move(error)]() mutable {
          owner->Error(generation, std::move(error));
        });
      }
      return absl::OkStatus();
    }

   private:
    std::weak_ptr<Impl> owner_;
    std::uint64_t generation_ = 0;
  };

  explicit Impl(DashMpdRefresherConfig config)
      : config_(std::move(config)),
        presentation_(config_.presentation),
        manifest_url_(config_.manifest_url) {}

  void Start() {
    if (stopped_ || started_) {
      return;
    }
    started_ = true;
    Schedule();
  }

  void Stop() {
    stopped_ = true;
    ++generation_;
    handle_.reset();
  }

  bool Post(std::function<void()> task) const {
    if (config_.runner->RunsTasksInCurrentSequence()) {
      task();
      return true;
    }
    return config_.runner->PostTask(std::move(task));
  }

 private:
  void Schedule() {
    if (stopped_) {
      return;
    }
    const DashRefreshPlan plan = PlanDashRefresh(*presentation_, manifest_url_);
    if (!plan.refresh) {
      if (plan.end_playback) {
        config_.on_update(DashMpdRefreshUpdate{.presentation = presentation_,
                                               .manifest_url = manifest_url_,
                                               .ended = true});
      }
      return;
    }
    const std::weak_ptr<Impl> weak = weak_from_this();
    config_.runner->PostDelayedTask(
        [weak, url = plan.manifest_url] {
          if (const std::shared_ptr<Impl> owner = weak.lock()) {
            owner->Request(url);
          }
        },
        plan.delay);
  }

  void Request(std::string url) {
    if (stopped_) {
      return;
    }
    handle_.reset();
    body_.clear();
    response_url_.clear();
    requested_url_ = std::move(url);
    const std::uint64_t request_generation = ++generation_;
    penumbra::HttpRequest request;
    request.method = penumbra::HttpMethod::kGet;
    request.url = requested_url_;
    request.request_class = penumbra::RequestClass::kManifest;
    request.priority = penumbra::RequestPriority::kHigh;
    request.connect_timeout = config_.connect_timeout;
    injected_cmcd_.clear();
    if (config_.cmcd.has_value()) {
      source::CmcdData data;
      data.object_type = source::CmcdObjectType::kManifest;
      data.streaming_format = source::CmcdStreamingFormat::kDash;
      data.session_id = config_.cmcd->session_id;
      if (!config_.cmcd->content_id.empty()) {
        data.content_id = config_.cmcd->content_id;
      }
      data.stream_type = source::CmcdStreamType::kLive;
      if (config_.cmcd->query) {
        auto query = source::SerializeCmcdQuery(data);
        if (!query.ok()) {
          NotifyCmcdError(query.status());
          return;
        }
        absl::Status status = source::AddCmcdQuery(request.url, *query);
        if (!status.ok()) {
          NotifyCmcdError(std::move(status));
          return;
        }
        injected_cmcd_ = std::move(*query);
      } else {
        auto headers = source::SerializeCmcdHeaders(data);
        if (!headers.ok()) {
          NotifyCmcdError(headers.status());
          return;
        }
        for (auto& [name, value] : *headers) {
          request.headers.push_back(
              {.name = std::move(name), .value = std::move(value)});
        }
      }
    }
    wire_url_ = request.url;
    auto receiver =
        std::make_shared<Receiver>(weak_from_this(), request_generation);
    auto started = config_.transport->Start(std::move(request), receiver);
    if (!started.ok()) {
      Notify(started.status());
      ScheduleRetry();
      return;
    }
    handle_ = std::move(*started);
  }

  void Response(std::uint64_t generation, penumbra::HttpResponseHead head) {
    if (stopped_ || generation != generation_) {
      return;
    }
    if (head.status < 200 || head.status >= 300) {
      Notify(absl::UnavailableError(
          "DASH MPD refresh returned a non-success status"));
      ScheduleRetry();
      return;
    }
    response_url_ = std::move(head.final_url);
  }

  void Chunk(std::uint64_t generation, const penumbra::HttpChunk& chunk) {
    if (stopped_ || generation != generation_) {
      return;
    }
    if (chunk.data.size() >
        config_.max_mpd_bytes - std::min(config_.max_mpd_bytes, body_.size())) {
      Notify(InvalidManifest("refreshed MPD exceeds configured byte limit"));
      ScheduleRetry();
      return;
    }
    body_.insert(body_.end(), chunk.data.span().begin(),
                 chunk.data.span().end());
  }

  void Complete(std::uint64_t generation, penumbra::HttpMetrics metrics) {
    if (stopped_ || generation != generation_) {
      return;
    }
    handle_.reset();
    std::string final_url = requested_url_;
    if (!response_url_.empty()) {
      final_url = std::move(response_url_);
    } else if (!metrics.final_url.empty()) {
      final_url = std::move(metrics.final_url);
    }
    if (!injected_cmcd_.empty() && final_url == wire_url_) {
      final_url = requested_url_;
    } else if (!injected_cmcd_.empty()) {
      auto logical_url =
          source::RemoveInjectedCmcdQuery(std::move(final_url), injected_cmcd_);
      if (!logical_url.ok()) {
        NotifyCmcdError(logical_url.status());
        return;
      }
      final_url = std::move(*logical_url);
    }
    const std::string xml(body_.begin(), body_.end());
    auto parsed =
        ParseDashMpd(xml, final_url,
                     DashParseOptions{.max_bytes = config_.max_mpd_bytes,
                                      .low_latency = config_.low_latency});
    if (!parsed.ok()) {
      Notify(parsed.status());
      ScheduleRetry();
      return;
    }
    auto refreshed = RefreshPresentation(presentation_, std::move(*parsed));
    if (!refreshed.ok()) {
      Notify(refreshed.status());
      ScheduleRetry();
      return;
    }
    presentation_ = std::move(*refreshed);
    manifest_url_ = std::move(final_url);
    config_.on_update(DashMpdRefreshUpdate{
        .presentation = presentation_,
        .manifest_url = manifest_url_,
        .ended = presentation_->type == PresentationType::kStatic});
    Schedule();
  }

  void Error(std::uint64_t generation, absl::Status error) {
    if (stopped_ || generation != generation_) {
      return;
    }
    handle_.reset();
    Notify(std::move(error));
    ScheduleRetry();
  }

  void Notify(absl::Status status) const {
    config_.on_update(std::move(status));
  }

  void NotifyCmcdError(absl::Status status) {
    status.SetPayload(kDashRefreshCmcdErrorPayload, absl::Cord(""));
    Stop();
    Notify(std::move(status));
  }

  void ScheduleRetry() {
    handle_.reset();
    body_.clear();
    ++generation_;
    if (stopped_) {
      return;
    }
    const absl::Duration delay =
        presentation_->live.has_value() &&
                presentation_->live->minimum_update_period.has_value()
            ? std::max(
                  absl::Seconds(1),
                  absl::Microseconds(presentation_->live->minimum_update_period
                                         ->InMicroseconds()))
            : absl::Seconds(1);
    const std::weak_ptr<Impl> weak = weak_from_this();
    config_.runner->PostDelayedTask(
        [weak] {
          if (const std::shared_ptr<Impl> owner = weak.lock()) {
            owner->Schedule();
          }
        },
        delay);
  }

  DashMpdRefresherConfig config_;
  std::shared_ptr<const Presentation> presentation_;
  std::string manifest_url_;
  std::string requested_url_;
  std::string wire_url_;
  std::string response_url_;
  std::string injected_cmcd_;
  std::vector<std::uint8_t> body_;
  std::unique_ptr<penumbra::HttpRequestHandle> handle_;
  std::uint64_t generation_ = 0;
  bool started_ = false;
  bool stopped_ = false;
};

DashMpdRefresher::DashMpdRefresher(DashMpdRefresherConfig config)
    : impl_(std::make_shared<Impl>(std::move(config))) {}

DashMpdRefresher::~DashMpdRefresher() { Stop(); }

void DashMpdRefresher::Start() {
  if (impl_ != nullptr) {
    const std::shared_ptr<Impl> impl = impl_;
    impl->Post([impl] { impl->Start(); });
  }
}

void DashMpdRefresher::Stop() {
  if (impl_ != nullptr) {
    const std::shared_ptr<Impl> impl = std::move(impl_);
    impl->Post([impl] { impl->Stop(); });
  }
}

}

absl::StatusOr<std::unique_ptr<PresentationRefresher>> CreateDashMpdRefresher(
    DashMpdRefresherConfig config) {
  if (config.presentation == nullptr ||
      config.presentation->protocol != Protocol::kDash ||
      config.transport == nullptr || config.runner == nullptr ||
      config.on_update == nullptr || config.max_mpd_bytes == 0 ||
      config.connect_timeout <= absl::ZeroDuration()) {
    return absl::InvalidArgumentError(
        "invalid DASH MPD refresher configuration");
  }
  return std::make_unique<DashMpdRefresher>(std::move(config));
}

}
