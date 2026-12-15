#ifndef PENUMBRA_APPLE_AVPLAYER_URL_PLAYER_H_
#define PENUMBRA_APPLE_AVPLAYER_URL_PLAYER_H_

#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "penumbra/interface/media_time.h"
#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/url_player.h"
#include "penumbra/interface/url_player_types.h"

namespace penumbra::apple {

class AvPlayerUrlPlayer final : public UrlPlayer {
 public:
  class Impl;
  class Lease;

  AvPlayerUrlPlayer(std::shared_ptr<Impl> impl, std::unique_ptr<Lease> lease);
  AvPlayerUrlPlayer(const AvPlayerUrlPlayer&) = delete;
  AvPlayerUrlPlayer& operator=(const AvPlayerUrlPlayer&) = delete;
  ~AvPlayerUrlPlayer() override;

  [[nodiscard]] absl::StatusOr<UrlMediaDescription> GetMediaDescription()
      const override;
  absl::Status Seek(SeekTicket ticket, MediaTime position) override;
  absl::Status FastSeek(SeekTicket ticket, MediaTime position) override;
  absl::Status SetBounds(OutputBounds bounds) override;
  absl::Status SelectAudioTrack(std::string_view id) override;
  absl::Status SelectTextTrack(std::string_view id) override;
  absl::Status SetVideoCeiling(
      const std::optional<VideoCeiling>& ceiling) override;
  absl::Status SetPlaybackRate(double rate) override;
  absl::Status SetPreservesPitch(bool preserves_pitch) override;
  absl::Status SetVolume(double volume) override;
  [[nodiscard]] absl::StatusOr<PlaybackSnapshot> GetSnapshot() const override;
  absl::Status Stop() override;

  [[nodiscard]] const void* VideoLayer() const;

 private:
  std::shared_ptr<Impl> impl_;
  std::unique_ptr<Lease> lease_;
};

class AvPlayerUrlPlayerProvider final : public UrlPlayerProvider {
 public:
  AvPlayerUrlPlayerProvider();
  AvPlayerUrlPlayerProvider(const AvPlayerUrlPlayerProvider&) = delete;
  AvPlayerUrlPlayerProvider& operator=(const AvPlayerUrlPlayerProvider&) =
      delete;
  ~AvPlayerUrlPlayerProvider() override;

  [[nodiscard]] absl::StatusOr<UrlPlayerCapabilities> GetUrlPlayerCapabilities()
      const override;
  absl::StatusOr<std::unique_ptr<UrlPlayer>> CreateUrlPlayer(
      UrlPlayerConfig config,
      std::shared_ptr<PlayerCallbacks> callbacks) override;

 private:
  std::shared_ptr<std::atomic<size_t>> active_;
};

}

#endif
