#include "penumbra/apple/media_player_now_playing_backend.h"

#import <Foundation/Foundation.h>
#import <MediaPlayer/MediaPlayer.h>

#include <memory>
#include <mutex>

namespace penumbra::apple {
namespace {

MPRemoteCommandHandlerStatus ToStatus(RemoteCommandResult result) {
  switch (result) {
    case RemoteCommandResult::kSuccess:
      return MPRemoteCommandHandlerStatusSuccess;
    case RemoteCommandResult::kNoActionableItem:
      return MPRemoteCommandHandlerStatusNoActionableNowPlayingItem;
    case RemoteCommandResult::kCommandFailed:
      return MPRemoteCommandHandlerStatusCommandFailed;
  }
  return MPRemoteCommandHandlerStatusCommandFailed;
}

}  // namespace

class MediaPlayerNowPlayingBackend::Impl {
 public:
  Impl() {
    MPRemoteCommandCenter* const center = MPRemoteCommandCenter.sharedCommandCenter;
    targets_ = [NSMutableArray array];
    Register(center.playCommand,
             [](RemoteCommandSink& sink, MPRemoteCommandEvent*) { return sink.OnPlay(); });
    Register(center.pauseCommand,
             [](RemoteCommandSink& sink, MPRemoteCommandEvent*) { return sink.OnPause(); });
    Register(center.togglePlayPauseCommand, [](RemoteCommandSink& sink, MPRemoteCommandEvent*) {
      return sink.OnTogglePlayPause();
    });
    Register(center.skipForwardCommand, [](RemoteCommandSink& sink, MPRemoteCommandEvent* event) {
      return sink.OnSkip(static_cast<MPSkipIntervalCommandEvent*>(event).interval);
    });
    Register(center.skipBackwardCommand, [](RemoteCommandSink& sink, MPRemoteCommandEvent* event) {
      return sink.OnSkip(-static_cast<MPSkipIntervalCommandEvent*>(event).interval);
    });
    Register(center.changePlaybackPositionCommand,
             [](RemoteCommandSink& sink, MPRemoteCommandEvent* event) {
               return sink.OnChangePosition(
                   static_cast<MPChangePlaybackPositionCommandEvent*>(event).positionTime);
             });
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  ~Impl() {
    [targets_ enumerateObjectsUsingBlock:^(NSArray* entry, NSUInteger, BOOL*) {
      [entry[0] removeTarget:entry[1]];
    }];
    Apply(RemoteCommandAvailability());
    MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo = nil;
  }

  void SetSink(RemoteCommandSink* sink) {
    const std::scoped_lock lock(mutex_);
    sink_ = sink;
  }

  static void Apply(const RemoteCommandAvailability& availability) {
    MPRemoteCommandCenter* const center = MPRemoteCommandCenter.sharedCommandCenter;
    center.playCommand.enabled = availability.play;
    center.pauseCommand.enabled = availability.pause;
    center.togglePlayPauseCommand.enabled = availability.toggle_play_pause;
    center.skipForwardCommand.enabled = availability.skip_forward;
    center.skipBackwardCommand.enabled = availability.skip_backward;
    center.changePlaybackPositionCommand.enabled = availability.change_position;
    if (availability.skip_interval_seconds > 0.0) {
      NSArray* const intervals = @[ @(availability.skip_interval_seconds) ];
      center.skipForwardCommand.preferredIntervals = intervals;
      center.skipBackwardCommand.preferredIntervals = intervals;
    }
  }

 private:
  template <typename Fn>
  void Register(MPRemoteCommand* command, Fn handler) {
    const id target =
        [command addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
          const std::scoped_lock lock(mutex_);
          if (sink_ == nullptr) {
            return MPRemoteCommandHandlerStatusNoActionableNowPlayingItem;
          }
          return ToStatus(handler(*sink_, event));
        }];
    [targets_ addObject:@[ command, target ]];
  }

  std::mutex mutex_;
  RemoteCommandSink* sink_ = nullptr;
  NSMutableArray* targets_;
};

MediaPlayerNowPlayingBackend::MediaPlayerNowPlayingBackend() : impl_(std::make_unique<Impl>()) {}

MediaPlayerNowPlayingBackend::~MediaPlayerNowPlayingBackend() = default;

void MediaPlayerNowPlayingBackend::Publish(const NowPlayingInfo& info) {
  NSMutableDictionary* const dictionary = [NSMutableDictionary dictionary];
  if (!info.metadata.title.empty()) {
    dictionary[MPMediaItemPropertyTitle] =
        [NSString stringWithUTF8String:info.metadata.title.c_str()];
  }
  if (!info.metadata.artist.empty()) {
    dictionary[MPMediaItemPropertyArtist] =
        [NSString stringWithUTF8String:info.metadata.artist.c_str()];
  }
  if (!info.metadata.album.empty()) {
    dictionary[MPMediaItemPropertyAlbumTitle] =
        [NSString stringWithUTF8String:info.metadata.album.c_str()];
  }
  dictionary[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(info.elapsed_seconds);
  dictionary[MPNowPlayingInfoPropertyPlaybackRate] = @(info.playback_rate);
  dictionary[MPNowPlayingInfoPropertyDefaultPlaybackRate] = @1.0;
  dictionary[MPNowPlayingInfoPropertyIsLiveStream] = @(info.live);
  if (info.has_duration) {
    dictionary[MPMediaItemPropertyPlaybackDuration] = @(info.duration_seconds);
  }
  MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo = dictionary;
}

void MediaPlayerNowPlayingBackend::Clear() {
  MPNowPlayingInfoCenter.defaultCenter.nowPlayingInfo = nil;
}

void MediaPlayerNowPlayingBackend::SetCommandAvailability(
    const RemoteCommandAvailability& availability) {
  Impl::Apply(availability);
}

void MediaPlayerNowPlayingBackend::SetCommandSink(RemoteCommandSink* sink) { impl_->SetSink(sink); }

}
