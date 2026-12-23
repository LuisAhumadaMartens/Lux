#include "penumbra/apple/sample_buffer_session.h"

#include <functional>
#include <memory>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/apple/sample_buffer_audio_output.h"
#include "penumbra/apple/sample_buffer_video_output.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {
namespace {

class SystemAudioRenderer final : public SampleBufferAudioRenderer {
 public:
  explicit SystemAudioRenderer(SampleBufferAudioOutput& output) : output_(output) {}

  absl::Status Enqueue(CMSampleBufferRef buffer) override { return output_.Enqueue(buffer); }
  [[nodiscard]] bool ReadyForMoreMediaData() const override {
    return output_.ReadyForMoreMediaData();
  }
  [[nodiscard]] absl::Status Status() const override { return output_.Status(); }
  void Flush() override { output_.Flush(); }
  void SetVolume(double volume) override { output_.SetVolume(volume); }
  void SetMuted(bool muted) override { output_.SetMuted(muted); }

 private:
  SampleBufferAudioOutput& output_;
};

class SystemSession final : public SampleBufferSession {
 public:
  SystemSession(std::unique_ptr<SampleBufferAudioOutput> audio,
                std::unique_ptr<SampleBufferVideoOutput> video)
      : audio_(std::move(audio)), video_(std::move(video)) {
    if (audio_ != nullptr) {
      audio_renderer_ = std::make_unique<SystemAudioRenderer>(*audio_);
    }
  }

  SystemSession(const SystemSession&) = delete;
  SystemSession& operator=(const SystemSession&) = delete;
  ~SystemSession() override { CancelWakes(); }

  SampleBufferVideoRenderer* Video() override { return video_.get(); }
  SampleBufferAudioRenderer* Audio() override { return audio_renderer_.get(); }

  absl::Status Start(MediaTime at, double rate, bool preserve_pitch) override {
    if (audio_ != nullptr) {
      return audio_->Play(at, rate, preserve_pitch);
    }
    return video_->Play(at, rate);
  }

  absl::Status SetRate(double rate, bool preserve_pitch) override {
    if (audio_ != nullptr) {
      return audio_->SetRate(rate, preserve_pitch);
    }
    if (rate > 0.0) {
      return video_->Play(video_->CurrentTime(), rate);
    }
    video_->Pause();
    return absl::OkStatus();
  }

  void Hold(MediaTime at) override {
    if (audio_ != nullptr) {
      audio_->Hold(at);
    } else {
      video_->Hold(at);
    }
  }

  [[nodiscard]] MediaTime Now() const override {
    return audio_ != nullptr ? audio_->CurrentTime() : video_->CurrentTime();
  }

  void WakeWhenReady(StreamType type, std::function<void()> wake) override {
    if (type == StreamType::kAudio && audio_ != nullptr) {
      audio_->NotifyWhenReady(std::move(wake));
    } else if (video_ != nullptr) {
      video_->NotifyWhenReady(std::move(wake));
    }
  }

  void WakeAt(MediaTime time, std::function<void()> wake) override {
    if (video_ != nullptr) {
      video_->NotifyWhenReached(time, std::move(wake));
    } else {
      audio_->NotifyWhenReached(time, std::move(wake));
    }
  }

  void CancelWakes() override {
    if (video_ != nullptr) {
      video_->NotifyWhenReady({});
      video_->NotifyWhenReached(MediaTime::Unknown(), {});
    }
    if (audio_ != nullptr) {
      audio_->NotifyWhenReady({});
      audio_->NotifyWhenReached(MediaTime::Unknown(), {});
    }
  }

  void WatchDecodingResumption(std::function<void()> wake) override {
    if (video_ != nullptr) {
      video_->SetDecodingResumptionCallback(wake);
    }
  }

  [[nodiscard]] CFTypeRef DisplayLayer() const override {
    return video_ != nullptr ? video_->DisplayLayer() : nullptr;
  }

 private:
  std::unique_ptr<SampleBufferAudioOutput> audio_;
  std::unique_ptr<SampleBufferVideoOutput> video_;
  std::unique_ptr<SystemAudioRenderer> audio_renderer_;
};

}

absl::StatusOr<std::unique_ptr<SampleBufferSession>> CreateSystemSampleBufferSession(
    bool has_video, bool has_audio) {
  if (!has_video && !has_audio) {
    return absl::InvalidArgumentError("a session needs a stream");
  }
  std::unique_ptr<SampleBufferAudioOutput> audio;
  if (has_audio) {
    audio = std::make_unique<SampleBufferAudioOutput>();
  }
  std::unique_ptr<SampleBufferVideoOutput> video;
  if (has_video) {
    video = std::make_unique<SampleBufferVideoOutput>(audio != nullptr ? audio->Synchronizer()
                                                                       : nullptr);
  }
  return std::make_unique<SystemSession>(std::move(audio), std::move(video));
}

}
