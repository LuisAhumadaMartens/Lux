#ifndef LUX_TEST_PENUMBRA_ANDROID_VIDEO_FAKE_CODEC_H_
#define LUX_TEST_PENUMBRA_ANDROID_VIDEO_FAKE_CODEC_H_

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/android/codec_platform.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/player.h"

namespace penumbra::android {

class FakeSequence final : public CodecSequence {
 public:
  void Post(Task task) override { tasks_.push_back(std::move(task)); }

  void Run(Task task) override {
    Drain();
    std::move(task)();
  }

  void Drain() {
    if (draining_) {
      return;
    }
    draining_ = true;
    while (!tasks_.empty()) {
      Task task = std::move(tasks_.front());
      tasks_.pop_front();
      std::move(task)();
    }
    draining_ = false;
  }

 private:
  std::deque<Task> tasks_;
  bool draining_ = false;
};

class FakeSurface final : public VideoSurface {
 public:
  explicit FakeSurface(std::string name) : name_(std::move(name)) {}
  [[nodiscard]] const std::string& Name() const { return name_; }

 private:
  std::string name_;
};

inline std::string NameOf(const VideoSurface& surface) {
  return dynamic_cast<const FakeSurface&>(surface).Name();
}

struct RequestedRate {
  std::string surface;
  FrameRateRequest request;

  friend bool operator==(const RequestedRate&, const RequestedRate&) = default;
};

struct QueuedInput {
  int32_t index = 0;
  std::vector<uint8_t> data;
  int64_t presentation_us = 0;
  bool end_of_stream = false;
};

struct Released {
  int32_t index = 0;
  std::optional<int64_t> render_time_ns;

  friend bool operator==(const Released&, const Released&) = default;
};

struct CodecRecord {
  CodecSetup setup;
  std::string surface;
  std::weak_ptr<CodecListener> listener;
  std::vector<QueuedInput> inputs;
  std::vector<Released> released;
  std::vector<uint64_t> flushes;
  bool started = false;
  bool destroyed = false;
  absl::Status queue_status;
  absl::Status surface_status;
  absl::Status release_status;
  absl::Status flush_status;
};

class FakeCodec final : public VideoCodec {
 public:
  FakeCodec(std::shared_ptr<CodecRecord> record, CodecLimits limits)
      : record_(std::move(record)), limits_(limits) {}
  FakeCodec(const FakeCodec&) = delete;
  FakeCodec& operator=(const FakeCodec&) = delete;
  ~FakeCodec() override { record_->destroyed = true; }

  [[nodiscard]] CodecLimits Limits() const override { return limits_; }

  absl::Status Start() override {
    record_->started = true;
    return absl::OkStatus();
  }

  absl::Status QueueInput(int32_t index, std::span<const uint8_t> data,
                          int64_t presentation_us,
                          bool end_of_stream) override {
    if (!record_->queue_status.ok()) {
      return record_->queue_status;
    }
    record_->inputs.push_back({.index = index,
                               .data = {data.begin(), data.end()},
                               .presentation_us = presentation_us,
                               .end_of_stream = end_of_stream});
    return absl::OkStatus();
  }

  absl::Status ReleaseOutput(int32_t index,
                             std::optional<int64_t> render_time_ns) override {
    record_->released.push_back(
        {.index = index, .render_time_ns = render_time_ns});
    return record_->release_status;
  }

  absl::Status SetSurface(const VideoSurface& surface) override {
    if (record_->surface_status.ok()) {
      record_->surface = NameOf(surface);
    }
    return record_->surface_status;
  }

  absl::Status Flush(uint64_t epoch) override {
    record_->flushes.push_back(epoch);
    return record_->flush_status;
  }

 private:
  std::shared_ptr<CodecRecord> record_;
  CodecLimits limits_;
};

class FakePlatform final : public CodecPlatform {
 public:
  absl::StatusOr<std::unique_ptr<VideoCodec>> CreateCodec(
      const CodecSetup& setup, const VideoSurface& surface,
      std::weak_ptr<CodecListener> listener) override {
    if (failing_codecs.contains(setup.decoder_name)) {
      return absl::InternalError("cannot configure " + setup.decoder_name);
    }
    auto record = std::make_shared<CodecRecord>();
    record->setup = setup;
    record->surface = NameOf(surface);
    record->listener = std::move(listener);
    codecs.push_back(record);
    return std::make_unique<FakeCodec>(std::move(record), limits);
  }

  absl::StatusOr<std::shared_ptr<const VideoSurface>> WindowSurface(
      void* native_window) override {
    if (!window_status.ok()) {
      return window_status;
    }
    return std::make_shared<const FakeSurface>(
        static_cast<const char*>(native_window));
  }

  absl::StatusOr<std::shared_ptr<const VideoSurface>> PlaceholderSurface()
      override {
    return std::make_shared<const FakeSurface>("placeholder");
  }

  void RequestFrameRate(const VideoSurface& surface,
                        const FrameRateRequest& request) override {
    rates.push_back({.surface = NameOf(surface), .request = request});
  }

  CodecLimits limits{.adaptive = true, .max_width = 1920, .max_height = 1080};
  std::vector<RequestedRate> rates;
  std::set<std::string> failing_codecs;
  absl::Status window_status;
  std::vector<std::shared_ptr<CodecRecord>> codecs;
};

class RecordingCallbacks final : public DecoderCallbacks {
 public:
  absl::Status OnDecoded(DecoderEvent event) override {
    events.push_back(std::move(event));
    return delivery;
  }

  absl::Status delivery;

  template <typename T>
  [[nodiscard]] std::vector<T> All() const {
    std::vector<T> found;
    for (const DecoderEvent& event : events) {
      if (const auto* detail = std::get_if<T>(&event.detail)) {
        found.push_back(*detail);
      }
    }
    return found;
  }

  std::vector<DecoderEvent> events;
};

}

#endif
