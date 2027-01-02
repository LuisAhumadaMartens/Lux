#ifndef PENUMBRA_INTERFACE_PLAYER_H_
#define PENUMBRA_INTERFACE_PLAYER_H_

#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <variant>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/decoded_frame.h"
#include "penumbra/interface/port_types.h"

namespace penumbra {

struct NeedsData {
  uint32_t track_id = 0;
  size_t max_samples = 0;
};

struct StateChanged {
  PlayerState state = PlayerState::kReady;
  std::optional<uint32_t> track_id;
};

struct PortError {
  absl::Status status;
  PortErrorCategory category = PortErrorCategory::kPlatform;
  RecoveryHint recovery = RecoveryHint::kFatal;
};

struct UrlMediaDescription;

struct MediaChanged {
  std::shared_ptr<const UrlMediaDescription> description = nullptr;
};

enum class PlaybackRequest : uint8_t { kPause, kResume };

struct PlaybackRequested {
  PlaybackRequest request = PlaybackRequest::kPause;
};

struct StreamingChanged {
  bool streaming = true;
};

struct PlayerEvent {
  SeekTicket ticket = 0;
  std::variant<NeedsData, StateChanged, PortError, MediaChanged,
               PlaybackRequested, StreamingChanged>
      detail;
};

class Port;
class UrlPlayerProvider;

class PlayerTestHooks {
 public:
  virtual ~PlayerTestHooks() = default;
  virtual absl::Status InjectError(PortError error) = 0;
};

class PlayerCallbacks {
 public:
  virtual ~PlayerCallbacks() = default;
  virtual absl::Status OnEvent(PlayerEvent event) = 0;
};

class PlaybackControl {
 public:
  virtual ~PlaybackControl() = default;
  virtual absl::Status Seek(SeekTicket ticket, MediaTime position) = 0;
  virtual absl::Status SetDisplaySettings(const DisplaySettings& display) {
    static_cast<void>(display);
    return absl::OkStatus();
  }
  virtual absl::Status SetAudioSessionSettings(
      const AudioSessionSettings& settings) {
    static_cast<void>(settings);
    return absl::OkStatus();
  }
  virtual absl::Status SetPlaybackRate(double rate) = 0;
  virtual absl::Status SetPreservesPitch(bool preserves_pitch) = 0;
  virtual absl::Status SetVolume(double volume) = 0;
  [[nodiscard]] virtual absl::StatusOr<PlaybackSnapshot> GetSnapshot()
      const = 0;
  virtual absl::Status Stop() = 0;
};

class Player : public PlaybackControl {
 public:
  virtual absl::Status WriteSamples(SeekTicket ticket, uint32_t track_id,
                                    std::span<const EncodedSample> samples) = 0;
  virtual absl::Status WriteFragment(SeekTicket ticket,
                                     uint32_t requested_track,
                                     const MediaFragment& fragment) = 0;
  virtual absl::Status EndOfStream(SeekTicket ticket, uint32_t track_id) = 0;
  virtual absl::Status Flush(SeekTicket ticket) = 0;
  virtual absl::Status TruncateTrack(SeekTicket ticket, uint32_t track_id,
                                     MediaTime from) {
    static_cast<void>(ticket);
    static_cast<void>(track_id);
    static_cast<void>(from);
    return absl::UnimplementedError("the port cannot truncate a track");
  }
  virtual absl::Status SetTimeline(const Timeline& timeline) {
    static_cast<void>(timeline);
    return absl::OkStatus();
  }
  virtual absl::Status SetBounds(uint32_t track_id, OutputBounds bounds) = 0;
  [[nodiscard]] virtual absl::StatusOr<std::optional<DecodedVideoFrame>>
  GetCurrentFrame(uint32_t track_id) const = 0;
  [[nodiscard]] virtual PlayerTestHooks* TestHooks() { return nullptr; }
};

class PlayerFactory {
 public:
  virtual ~PlayerFactory() = default;
  [[nodiscard]] virtual absl::StatusOr<PortLimits> GetLimits() const = 0;
  virtual absl::StatusOr<std::unique_ptr<Player>> CreatePlayer(
      PlayerConfig config, std::shared_ptr<PlayerCallbacks> callbacks) = 0;
  [[nodiscard]] virtual Port* AsPort() { return nullptr; }
  [[nodiscard]] virtual UrlPlayerProvider* AsUrlPlayerProvider() {
    return nullptr;
  }
};

class CapabilityProvider {
 public:
  virtual ~CapabilityProvider() = default;
  [[nodiscard]] virtual absl::StatusOr<DecodingCapability> QueryDecoding(
      const CapabilityRequest& request) const = 0;
  virtual void ObserveRendition(std::string_view source_track_id,
                                const CapabilityRequest& request) const {
    static_cast<void>(source_track_id);
    static_cast<void>(request);
  }
  [[nodiscard]] virtual absl::StatusOr<bool> CanChangeType(
      const StreamConfig& from, const StreamConfig& to) const = 0;
};

}

#endif
