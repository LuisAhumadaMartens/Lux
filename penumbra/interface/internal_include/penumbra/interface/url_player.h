#ifndef PENUMBRA_INTERFACE_URL_PLAYER_H_
#define PENUMBRA_INTERFACE_URL_PLAYER_H_

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/url_player_types.h"

namespace penumbra {

class UrlPlayer : public PlaybackControl {
 public:
  [[nodiscard]] virtual absl::StatusOr<UrlMediaDescription>
  GetMediaDescription() const = 0;
  virtual absl::Status FastSeek(SeekTicket ticket, MediaTime position) {
    return Seek(ticket, position);
  }
  virtual absl::Status SetBounds(OutputBounds bounds) = 0;
  virtual absl::Status SelectAudioTrack(std::string_view id) {
    static_cast<void>(id);
    return absl::UnimplementedError(
        "the URL player cannot select an audio track");
  }
  virtual absl::Status SelectTextTrack(std::string_view id) {
    static_cast<void>(id);
    return absl::UnimplementedError(
        "the URL player cannot select a text track");
  }
  virtual absl::Status SetVideoCeiling(
      const std::optional<VideoCeiling>& ceiling) {
    static_cast<void>(ceiling);
    return absl::UnimplementedError(
        "the URL player cannot limit its renditions");
  }
  virtual absl::Status SetExternalPlaybackAllowed(bool allowed) {
    static_cast<void>(allowed);
    return absl::UnimplementedError("the URL player has no external playback");
  }
};

class UrlPlayerProvider {
 public:
  virtual ~UrlPlayerProvider() = default;
  [[nodiscard]] virtual absl::StatusOr<UrlPlayerCapabilities>
  GetUrlPlayerCapabilities() const {
    return UrlPlayerCapabilities{};
  }
  virtual absl::StatusOr<std::unique_ptr<UrlPlayer>> CreateUrlPlayer(
      UrlPlayerConfig config, std::shared_ptr<PlayerCallbacks> callbacks) {
    const UrlPlayerConfig discarded = std::move(config);
    const std::shared_ptr<PlayerCallbacks> released = std::move(callbacks);
    return absl::UnimplementedError("the port has no URL player");
  }
};

}

#endif
