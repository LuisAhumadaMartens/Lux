#ifndef PENUMBRA_APPLE_MEDIA_PLAYER_NOW_PLAYING_BACKEND_H_
#define PENUMBRA_APPLE_MEDIA_PLAYER_NOW_PLAYING_BACKEND_H_

#include <memory>

#include "penumbra/apple/now_playing_controller.h"

namespace penumbra::apple {

class MediaPlayerNowPlayingBackend final : public NowPlayingBackend {
 public:
  MediaPlayerNowPlayingBackend();
  MediaPlayerNowPlayingBackend(const MediaPlayerNowPlayingBackend&) = delete;
  MediaPlayerNowPlayingBackend& operator=(const MediaPlayerNowPlayingBackend&) =
      delete;
  ~MediaPlayerNowPlayingBackend() override;

  void Publish(const NowPlayingInfo& info) override;
  void Clear() override;
  void SetCommandAvailability(
      const RemoteCommandAvailability& availability) override;
  void SetCommandSink(RemoteCommandSink* sink) override;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}

#endif
