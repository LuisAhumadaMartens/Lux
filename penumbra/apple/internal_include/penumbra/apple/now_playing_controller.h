#ifndef PENUMBRA_APPLE_NOW_PLAYING_CONTROLLER_H_
#define PENUMBRA_APPLE_NOW_PLAYING_CONTROLLER_H_

#include <string>

namespace penumbra::apple {

struct NowPlayingMetadata {
  std::string title;
  std::string artist;
  std::string album;
};

struct NowPlayingState {
  double elapsed_seconds = 0.0;
  double duration_seconds = 0.0;
  double playback_rate = 1.0;
  double wall_seconds = 0.0;
  bool playing = false;
  bool live = false;
  bool seekable = true;
  bool seek_locked = false;
};

struct NowPlayingInfo {
  NowPlayingMetadata metadata;
  double elapsed_seconds = 0.0;
  double duration_seconds = 0.0;
  double playback_rate = 0.0;
  bool has_duration = false;
  bool live = false;
};

struct RemoteCommandAvailability {
  bool play = false;
  bool pause = false;
  bool toggle_play_pause = false;
  bool skip_forward = false;
  bool skip_backward = false;
  bool change_position = false;
  double skip_interval_seconds = 0.0;

  friend bool operator==(const RemoteCommandAvailability&,
                         const RemoteCommandAvailability&) = default;
};

enum class RemoteCommandResult {
  kSuccess,
  kNoActionableItem,
  kCommandFailed,
};

class RemoteCommandSink {
 public:
  virtual ~RemoteCommandSink() = default;
  virtual RemoteCommandResult OnPlay() = 0;
  virtual RemoteCommandResult OnPause() = 0;
  virtual RemoteCommandResult OnTogglePlayPause() = 0;
  virtual RemoteCommandResult OnSkip(double delta_seconds) = 0;
  virtual RemoteCommandResult OnChangePosition(double position_seconds) = 0;
};

class NowPlayingBackend {
 public:
  virtual ~NowPlayingBackend() = default;
  virtual void Publish(const NowPlayingInfo& info) = 0;
  virtual void Clear() = 0;
  virtual void SetCommandAvailability(
      const RemoteCommandAvailability& availability) = 0;
  virtual void SetCommandSink(RemoteCommandSink* sink) = 0;
};

class TransportControl {
 public:
  virtual ~TransportControl() = default;
  virtual void Play() = 0;
  virtual void Pause() = 0;
  virtual void SeekTo(double position_seconds) = 0;
  [[nodiscard]] virtual double CurrentTimeSeconds() const = 0;
};

struct NowPlayingConfig {
  bool enabled = true;
  double skip_interval_seconds = 10.0;
  double position_tolerance_seconds = 0.25;
};

class NowPlayingController final : public RemoteCommandSink {
 public:
  NowPlayingController(const NowPlayingConfig& config,
                       NowPlayingBackend& backend, TransportControl& transport);
  NowPlayingController(const NowPlayingController&) = delete;
  NowPlayingController& operator=(const NowPlayingController&) = delete;
  ~NowPlayingController() override;

  void SetMetadata(const NowPlayingMetadata& metadata);
  void Update(const NowPlayingState& state);
  void Clear();

  RemoteCommandResult OnPlay() override;
  RemoteCommandResult OnPause() override;
  RemoteCommandResult OnTogglePlayPause() override;
  RemoteCommandResult OnSkip(double delta_seconds) override;
  RemoteCommandResult OnChangePosition(double position_seconds) override;

 private:
  [[nodiscard]] bool HasItem() const { return config_.enabled && has_state_; }
  [[nodiscard]] bool CanSeek() const;
  [[nodiscard]] RemoteCommandAvailability Availability() const;
  [[nodiscard]] NowPlayingInfo BuildInfo() const;
  [[nodiscard]] bool NeedsPublish(const NowPlayingState& state) const;
  [[nodiscard]] RemoteCommandResult SeekClamped(double target_seconds);
  void ApplyAvailability();

  NowPlayingConfig config_;
  NowPlayingBackend& backend_;
  TransportControl& transport_;
  NowPlayingMetadata metadata_;
  NowPlayingState state_;
  NowPlayingState published_state_;
  RemoteCommandAvailability availability_;
  bool has_state_ = false;
  bool published_ = false;
  bool metadata_dirty_ = false;
};

}

#endif
