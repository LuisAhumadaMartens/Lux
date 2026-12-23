#include "penumbra/android/video_output.h"

#include <memory>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/codec_platform.h"

namespace penumbra::android {

AndroidVideoOutput::AndroidVideoOutput(std::shared_ptr<CodecPlatform> platform,
                                       std::shared_ptr<CodecSequence> sequence)
    : platform_(std::move(platform)), sequence_(std::move(sequence)) {}

absl::Status AndroidVideoOutput::SetWindow(void* native_window) {
  absl::Status status;
  sequence_->Run(
      [this, native_window, &status] { status = Move(native_window); });
  return status;
}

bool AndroidVideoOutput::HasWindow() const { return window_ != nullptr; }

absl::StatusOr<std::shared_ptr<const VideoSurface>>
AndroidVideoOutput::CurrentSurface() {
  if (window_ != nullptr) {
    return window_;
  }
  if (placeholder_ == nullptr) {
    auto created = platform_->PlaceholderSurface();
    if (!created.ok()) {
      return created.status();
    }
    placeholder_ = *std::move(created);
  }
  return placeholder_;
}

void AndroidVideoOutput::Attach(const std::shared_ptr<SurfaceClient>& client) {
  std::erase_if(clients_, [](const std::weak_ptr<SurfaceClient>& entry) {
    return entry.expired();
  });
  clients_.push_back(client);
}

absl::Status AndroidVideoOutput::Move(void* native_window) {
  const std::shared_ptr<const VideoSurface> previous = std::move(window_);
  window_.reset();
  absl::Status result;
  if (native_window != nullptr) {
    auto created = platform_->WindowSurface(native_window);
    if (created.ok()) {
      window_ = *std::move(created);
    } else {
      result = created.status();
    }
  }
  const auto target = CurrentSurface();
  const std::vector<std::weak_ptr<SurfaceClient>> clients = clients_;
  for (const auto& entry : clients) {
    const auto client = entry.lock();
    if (client == nullptr) {
      continue;
    }
    const absl::Status moved =
        target.ok() ? client->MoveTo(**target) : target.status();
    if (!moved.ok()) {
      client->Abandon(moved);
    }
  }
  return result;
}

}
