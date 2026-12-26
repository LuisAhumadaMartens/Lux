#include "umbra/source/local_file_transport.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/time/time.h"
#include "penumbra/interface/http_transport.h"
#include "penumbra/interface/stream_provider.h"
#include "umbra/base/task_runner.h"

namespace umbra::source {
namespace {

absl::Duration Now() {
  return absl::FromChrono(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()));
}

class FileResponse final : public penumbra::ByteStreamCallbacks,
                           public std::enable_shared_from_this<FileResponse> {
 public:
  FileResponse(std::string url, std::optional<penumbra::ByteRange> range,
               std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks,
               std::shared_ptr<base::SequencedTaskRunner> runner)
      : url_(std::move(url)),
        range_(range),
        callbacks_(std::move(callbacks)),
        runner_(std::move(runner)),
        request_start_(Now()) {}

  void Stop() { stopped_ = true; }

  absl::Status OnOpen(penumbra::ByteStreamInfo info) override {
    penumbra::HttpResponseHead head;
    head.status = 200;
    head.final_url = url_;
    std::optional<uint64_t> length = info.size;
    if (range_.has_value()) {
      const uint64_t size = info.size.value_or(0);
      length = range_->offset < size ? size - range_->offset : 0;
      if (range_->length.has_value()) {
        length = std::min(*length, *range_->length);
      }
      if (*length == 0) {
        Refuse(416);
        return absl::CancelledError("the response has no body");
      }
      head.status = 206;
      head.headers.push_back(
          {.name = "Content-Range",
           .value = absl::StrCat("bytes ", range_->offset, "-",
                                 range_->offset + *length - 1, "/", size)});
    }
    if (length.has_value()) {
      head.headers.push_back(
          {.name = "Content-Length", .value = absl::StrCat(*length)});
    }
    status_ = head.status;
    Respond(std::move(head));
    return absl::OkStatus();
  }

  absl::Status OnData(penumbra::ByteStreamChunk chunk) override {
    body_bytes_ += chunk.data.size();
    Deliver([data = std::move(chunk.data), arrival = chunk.arrival_time](
                penumbra::HttpTransportCallbacks& callbacks) mutable {
      return callbacks.OnChunk(
          {.data = std::move(data), .arrival_time = arrival});
    });
    return absl::OkStatus();
  }

  absl::Status OnEnd() override {
    Complete();
    return absl::OkStatus();
  }

  absl::Status OnError(absl::Status error) override {
    if (status_ == 0) {
      if (absl::IsNotFound(error) || absl::IsFailedPrecondition(error)) {
        Refuse(404);
        return absl::OkStatus();
      }
      if (absl::IsPermissionDenied(error)) {
        Refuse(403);
        return absl::OkStatus();
      }
    }
    Deliver([error = std::move(error)](
                penumbra::HttpTransportCallbacks& callbacks) mutable {
      return callbacks.OnError(std::move(error));
    });
    return absl::OkStatus();
  }

 private:
  template <typename Call>
  void Deliver(Call call) {
    static_cast<void>(runner_->PostTask(
        [self = shared_from_this(), call = std::move(call)]() mutable {
          if (!self->stopped_ && !call(*self->callbacks_).ok()) {
            self->Stop();
          }
        }));
  }

  void Respond(penumbra::HttpResponseHead head) {
    Deliver([head = std::move(head)](
                penumbra::HttpTransportCallbacks& callbacks) mutable {
      return callbacks.OnResponse(std::move(head));
    });
  }

  void Refuse(int status) {
    status_ = status;
    penumbra::HttpResponseHead head;
    head.status = status;
    head.final_url = url_;
    Respond(std::move(head));
    Complete();
  }

  void Complete() {
    penumbra::HttpMetrics metrics;
    metrics.status = status_;
    metrics.final_url = url_;
    metrics.request_start = request_start_;
    metrics.response_start = request_start_;
    metrics.completion = Now();
    metrics.body_bytes = body_bytes_;
    Deliver([metrics = std::move(metrics)](
                penumbra::HttpTransportCallbacks& callbacks) mutable {
      return callbacks.OnComplete(std::move(metrics));
    });
  }

  std::string url_;
  std::optional<penumbra::ByteRange> range_;
  std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks_;
  std::shared_ptr<base::SequencedTaskRunner> runner_;
  absl::Duration request_start_;
  std::atomic_bool stopped_ = false;
  int status_ = 0;
  uint64_t body_bytes_ = 0;
};

class FileRequestHandle final : public penumbra::HttpRequestHandle {
 public:
  FileRequestHandle(std::unique_ptr<penumbra::ByteStream> stream,
                    std::shared_ptr<FileResponse> response)
      : stream_(std::move(stream)), response_(std::move(response)) {}

  FileRequestHandle(const FileRequestHandle&) = delete;
  FileRequestHandle& operator=(const FileRequestHandle&) = delete;
  ~FileRequestHandle() override { response_->Stop(); }

  void Cancel() override {
    response_->Stop();
    stream_->Cancel();
  }
  absl::Status Pause() override { return stream_->Pause(); }
  absl::Status Resume() override { return stream_->Resume(); }

 private:
  std::unique_ptr<penumbra::ByteStream> stream_;
  std::shared_ptr<FileResponse> response_;
};

}

LocalFileTransport::LocalFileTransport(
    std::shared_ptr<penumbra::ByteStreamProvider> files,
    std::shared_ptr<penumbra::HttpTransport> network,
    std::shared_ptr<base::SequencedTaskRunner> runner)
    : files_(std::move(files)),
      network_(std::move(network)),
      runner_(std::move(runner)) {}

void LocalFileTransport::SetTlsPostQuantumMode(
    penumbra::TlsPostQuantumMode mode) {
  network_->SetTlsPostQuantumMode(mode);
}

absl::StatusOr<std::unique_ptr<penumbra::HttpRequestHandle>>
LocalFileTransport::Start(
    penumbra::HttpRequest request,
    std::shared_ptr<penumbra::HttpTransportCallbacks> callbacks) {
  if (request.method != penumbra::HttpMethod::kGet ||
      !absl::StartsWithIgnoreCase(request.url, "file:")) {
    return network_->Start(std::move(request), std::move(callbacks));
  }
  auto response = std::make_shared<FileResponse>(request.url, request.range,
                                                 std::move(callbacks), runner_);
  penumbra::ByteStreamRequest stream_request;
  stream_request.url = std::move(request.url);
  stream_request.request_class = request.request_class;
  if (request.range.has_value()) {
    stream_request.offset = request.range->offset;
    stream_request.length = request.range->length;
  }
  absl::StatusOr<std::unique_ptr<penumbra::ByteStream>> stream =
      files_->Open(std::move(stream_request), response);
  if (!stream.ok()) {
    return stream.status();
  }
  return std::make_unique<FileRequestHandle>(*std::move(stream),
                                             std::move(response));
}

absl::Status LocalFileTransport::Stop() { return network_->Stop(); }

}
