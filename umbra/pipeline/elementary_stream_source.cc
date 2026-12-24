#include "umbra/pipeline/elementary_stream_source.h"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/time/time.h"
#include "penumbra/interface/encoded_sample.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/base/error_detail.h"
#include "umbra/base/sequence_checker.h"
#include "umbra/base/status.h"
#include "umbra/base/task_runner.h"
#include "umbra/base/url_redactor.h"
#include "umbra/pipeline/sample_source.h"
#include "umbra/pipeline/stream_configuration.h"
#include "umbra/source/sequenced_receiver.h"
#include "umbra/source/source_error.h"

namespace umbra::pipeline {
namespace {

base::ErrorDetail DetailFor(const absl::Status& status) {
  const auto attached = base::GetErrorDetail(status);
  if (attached.ok() && attached->has_value()) {
    base::ErrorDetail detail = **attached;
    detail.severity = base::ErrorSeverity::kFatal;
    detail.context.insert_or_assign(
        "status", std::string(absl::StatusCodeToString(status.code())));
    return detail;
  }
  const base::ErrorCatalogueEntry* entry =
      base::FindError(base::ErrorCode::kSourceReadFailed);
  assert(entry != nullptr);
  return {entry->code,
          entry->category,
          base::ErrorSeverity::kFatal,
          entry->retryable,
          {{"status", std::string(absl::StatusCodeToString(status.code()))}},
          nullptr};
}

}

class ElementaryStreamSource::Impl final
    : public std::enable_shared_from_this<Impl> {
 public:
  Impl(std::shared_ptr<penumbra::ElementaryStreamProvider> provider,
       penumbra::ElementaryStreamRequest request,
       std::shared_ptr<base::SequencedTaskRunner> runner,
       std::shared_ptr<const base::UrlRedactor> redactor,
       ElementaryStreamSourceOptions options)
      : provider_(std::move(provider)),
        request_(std::move(request)),
        runner_(std::move(runner)),
        redactor_(std::move(redactor)),
        options_(std::move(options)) {
    sequence_.DetachFromSequence();
  }

  void Open(std::shared_ptr<SampleSink> sink) {
    assert(sequence_.CalledOnValidSequence());
    if (closed_ || stream_ != nullptr) {
      return;
    }
    sink_ = std::move(sink);
    receiver_ = source::SequencedReceiver<Impl>::Create(runner_, this);
    absl::StatusOr<std::unique_ptr<penumbra::ElementaryStream>> stream =
        provider_->Open(request_, std::make_shared<Callbacks>(receiver_));
    if (!stream.ok()) {
      Fail(MapError(stream.status()));
      return;
    }
    stream_ = *std::move(stream);
  }

  void RequestSamples(penumbra::SeekTicket ticket, uint32_t track_id,
                      size_t max_samples) {
    assert(sequence_.CalledOnValidSequence());
    if (closed_ || !opened_ || !tracks_.contains(track_id)) {
      return;
    }
    ticket_ = ticket;
    grants_[track_id] += max_samples;
    Deliver(track_id);
    UpdateFlow();
  }

  void Seek(penumbra::SeekTicket ticket) {
    assert(sequence_.CalledOnValidSequence());
    if (closed_) {
      return;
    }
    ticket_ = ticket;
    grants_.clear();
    eos_sent_.clear();
    UpdateFlow();
  }

  void Close() {
    if (closed_) {
      return;
    }
    closed_ = true;
    if (receiver_ != nullptr) {
      receiver_->Cancel();
      receiver_.reset();
    }
    if (stream_ != nullptr) {
      stream_->Cancel();
      stream_.reset();
    }
    samples_.clear();
    queued_bytes_ = 0;
    sink_.reset();
  }

  void HandleStreams(std::vector<penumbra::StreamInfo> streams) {
    assert(sequence_.CalledOnValidSequence());
    if (closed_ || opened_) {
      return;
    }
    SourceDescription description;
    for (penumbra::StreamInfo& stream : streams) {
      if (stream.type() == penumbra::StreamType::kText) {
        continue;
      }
      tracks_.insert(stream.track_id);
      configurations_[stream.track_id] =
          std::make_shared<const penumbra::StreamInfo>(stream);
      const penumbra::OutputMode output_mode =
          SampleOutputMode(options_.capabilities.get(), stream);
      if (output_mode == penumbra::OutputMode::kPunchOut) {
        description.output_mode = output_mode;
      }
      description.streams.push_back({.info = std::move(stream),
                                     .encryption_scheme = std::nullopt,
                                     .output_mode = output_mode});
    }
    if (description.streams.empty()) {
      Fail(MapError(absl::InvalidArgumentError(
          "the source has no stream that Lux can play")));
      return;
    }
    opened_ = true;
    sink_->OnOpened(std::move(description));
  }

  void HandleSample(penumbra::EncodedSample sample) {
    assert(sequence_.CalledOnValidSequence());
    if (closed_ || !opened_) {
      return;
    }
    const uint32_t track_id = sample.track_id;
    const auto configuration = configurations_.find(track_id);
    if (configuration == configurations_.end()) {
      return;
    }
    if (sample.config_change != nullptr) {
      configuration->second = sample.config_change;
    } else {
      sample.config_change = configuration->second;
    }
    queued_bytes_ += sample.data.size();
    samples_[track_id].push_back(std::move(sample));
    Deliver(track_id);
    UpdateFlow();
  }

  void HandleEnd() {
    assert(sequence_.CalledOnValidSequence());
    if (closed_) {
      return;
    }
    if (!opened_) {
      Fail(MapError(absl::UnavailableError(
          "the stream ended before it described its tracks")));
      return;
    }
    ended_ = true;
    for (const uint32_t track_id : tracks_) {
      Deliver(track_id);
    }
  }

  void HandleError(const absl::Status& error) {
    assert(sequence_.CalledOnValidSequence());
    if (closed_) {
      return;
    }
    Fail(MapError(error));
  }

 private:
  class Callbacks final : public penumbra::ElementaryStreamCallbacks {
   public:
    explicit Callbacks(std::shared_ptr<source::SequencedReceiver<Impl>> target)
        : target_(std::move(target)) {}

    absl::Status OnStreams(std::vector<penumbra::StreamInfo> streams) override {
      return target_->Post([streams = std::move(streams)](Impl& impl) mutable {
        impl.HandleStreams(std::move(streams));
      });
    }

    absl::Status OnSample(penumbra::EncodedSample sample,
                          absl::Duration arrival_time) override {
      static_cast<void>(arrival_time);
      return target_->Post([sample = std::move(sample)](Impl& impl) mutable {
        impl.HandleSample(std::move(sample));
      });
    }

    absl::Status OnEnd() override {
      return target_->Post([](Impl& impl) { impl.HandleEnd(); });
    }

    absl::Status OnError(absl::Status error) override {
      return target_->Post(
          [error = std::move(error)](Impl& impl) { impl.HandleError(error); });
    }

   private:
    std::shared_ptr<source::SequencedReceiver<Impl>> target_;
  };

  absl::Status MapError(const absl::Status& error) const {
    const absl::StatusOr<std::optional<base::ErrorDetail>> detail =
        base::GetErrorDetail(error);
    if (detail.ok() && detail->has_value()) {
      return error;
    }
    base::ErrorCode code = base::ErrorCode::kSourceReadFailed;
    absl::StatusCode status_code = absl::StatusCode::kUnavailable;
    switch (error.code()) {
      case absl::StatusCode::kNotFound:
        code = base::ErrorCode::kSourceNotFound;
        status_code = absl::StatusCode::kNotFound;
        break;
      case absl::StatusCode::kUnauthenticated:
      case absl::StatusCode::kPermissionDenied:
        code = base::ErrorCode::kSourceAccessDenied;
        status_code = absl::StatusCode::kPermissionDenied;
        break;
      case absl::StatusCode::kInvalidArgument:
      case absl::StatusCode::kFailedPrecondition:
      case absl::StatusCode::kUnimplemented:
      case absl::StatusCode::kDataLoss:
        code = base::ErrorCode::kSourceNotReadable;
        status_code = absl::StatusCode::kInvalidArgument;
        break;
      case absl::StatusCode::kDeadlineExceeded:
        code = base::ErrorCode::kNetworkTimeout;
        break;
      default:
        break;
    }
    return source::MakeSourceError(
        code, status_code, error.message(),
        {{"url", request_.url},
         {"status", std::string(absl::StatusCodeToString(error.code()))}},
        *redactor_);
  }

  void Fail(const absl::Status& status) {
    if (sink_ != nullptr && !closed_) {
      const std::shared_ptr<SampleSink> sink = sink_;
      if (opened_) {
        sink->OnSourceError(DetailFor(status));
      } else {
        sink->OnOpenFailed(DetailFor(status));
      }
    }
    Close();
  }

  void Deliver(uint32_t track_id) {
    if (sink_ == nullptr || !opened_) {
      return;
    }
    size_t& grant = grants_[track_id];
    std::deque<penumbra::EncodedSample>& queue = samples_[track_id];
    if (grant != 0 && !queue.empty()) {
      std::vector<penumbra::EncodedSample> batch;
      while (!queue.empty() && grant != 0) {
        queued_bytes_ -= queue.front().data.size();
        batch.push_back(std::move(queue.front()));
        queue.pop_front();
        --grant;
      }
      sink_->OnSamples(ticket_, track_id, std::move(batch));
      if (closed_) {
        return;
      }
    }
    if (ended_ && grants_[track_id] != 0 && samples_[track_id].empty() &&
        eos_sent_.insert(track_id).second) {
      sink_->OnEndOfStream(ticket_, track_id);
    }
  }

  bool AnyTrackStarving() const {
    return std::ranges::any_of(grants_, [this](const auto& entry) {
      const auto found = samples_.find(entry.first);
      return entry.second != 0 &&
             (found == samples_.end() || found->second.empty());
    });
  }

  void UpdateFlow() {
    if (closed_ || stream_ == nullptr || ended_) {
      return;
    }
    const bool starving = AnyTrackStarving();
    if (!paused_ && queued_bytes_ > options_.pause_threshold_bytes &&
        !starving) {
      paused_ = stream_->Pause().ok();
    } else if (paused_ &&
               (starving ||
                queued_bytes_ <= options_.pause_threshold_bytes / 2)) {
      paused_ = !stream_->Resume().ok();
    }
  }

  std::shared_ptr<penumbra::ElementaryStreamProvider> provider_;
  penumbra::ElementaryStreamRequest request_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  std::shared_ptr<const base::UrlRedactor> redactor_;
  ElementaryStreamSourceOptions options_;
  base::SequenceChecker sequence_;
  std::shared_ptr<SampleSink> sink_;
  std::shared_ptr<source::SequencedReceiver<Impl>> receiver_;
  std::unique_ptr<penumbra::ElementaryStream> stream_;
  std::set<uint32_t> tracks_;
  std::map<uint32_t, std::shared_ptr<const penumbra::StreamInfo>>
      configurations_;
  std::map<uint32_t, std::deque<penumbra::EncodedSample>> samples_;
  std::map<uint32_t, size_t> grants_;
  std::set<uint32_t> eos_sent_;
  penumbra::SeekTicket ticket_ = 0;
  size_t queued_bytes_ = 0;
  bool opened_ = false;
  bool ended_ = false;
  bool paused_ = false;
  bool closed_ = false;
};

ElementaryStreamSource::ElementaryStreamSource(std::shared_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

absl::StatusOr<std::unique_ptr<ElementaryStreamSource>>
ElementaryStreamSource::Create(
    std::shared_ptr<penumbra::ElementaryStreamProvider> provider,
    penumbra::ElementaryStreamRequest request,
    std::shared_ptr<base::SequencedTaskRunner> runner,
    std::shared_ptr<const base::UrlRedactor> redactor,
    ElementaryStreamSourceOptions options) {
  if (provider == nullptr || runner == nullptr || redactor == nullptr) {
    return absl::InvalidArgumentError(
        "elementary stream source dependencies must be provided");
  }
  return std::unique_ptr<ElementaryStreamSource>(
      new ElementaryStreamSource(std::make_shared<Impl>(
          std::move(provider), std::move(request), std::move(runner),
          std::move(redactor), std::move(options))));
}

ElementaryStreamSource::~ElementaryStreamSource() { Close(); }

void ElementaryStreamSource::Open(std::shared_ptr<SampleSink> sink) {
  impl_->Open(std::move(sink));
}

void ElementaryStreamSource::RequestSamples(penumbra::SeekTicket ticket,
                                            uint32_t track_id,
                                            size_t max_samples) {
  impl_->RequestSamples(ticket, track_id, max_samples);
}

SeekPoint ElementaryStreamSource::ResolveSeek(penumbra::MediaTime position,
                                              SeekMode mode,
                                              FastSeekSnap snap) const {
  static_cast<void>(mode);
  static_cast<void>(snap);
  return {.presentation_time = position, .decode_time = position};
}

void ElementaryStreamSource::Seek(penumbra::SeekTicket ticket,
                                  penumbra::MediaTime decode_position) {
  static_cast<void>(decode_position);
  impl_->Seek(ticket);
}

void ElementaryStreamSource::Close() { impl_->Close(); }

}
