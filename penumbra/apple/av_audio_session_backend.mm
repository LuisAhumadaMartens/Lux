#include "penumbra/apple/av_audio_session_backend.h"

#import <AVFAudio/AVFAudio.h>
#import <Foundation/Foundation.h>
#include <TargetConditionals.h>

#include "absl/status/status.h"
#include "absl/strings/str_cat.h"

namespace penumbra::apple {
namespace {

absl::Status FromError(const char* call, NSError* error) {
  return absl::InternalError(absl::StrCat(call, " failed: ", error.localizedDescription.UTF8String,
                                          " (", static_cast<long>(error.code), ")"));
}

AVAudioSessionCategory CategoryName(AudioSessionCategory category) {
  switch (category) {
    case AudioSessionCategory::kPlayback:
      return AVAudioSessionCategoryPlayback;
    case AudioSessionCategory::kAmbient:
      return AVAudioSessionCategoryAmbient;
  }
  return AVAudioSessionCategoryPlayback;
}

AVAudioSessionMode ModeName(AudioSessionMode mode) {
  switch (mode) {
    case AudioSessionMode::kMoviePlayback:
      return AVAudioSessionModeMoviePlayback;
    case AudioSessionMode::kDefault:
      return AVAudioSessionModeDefault;
    case AudioSessionMode::kSpokenAudio:
      return AVAudioSessionModeSpokenAudio;
  }
  return AVAudioSessionModeMoviePlayback;
}

}

absl::Status AvAudioSessionBackend::Configure(const AudioSessionConfig& config) {
  AVAudioSession* session = [AVAudioSession sharedInstance];
  NSError* error = nil;
#if TARGET_OS_IOS
  const bool long_form = config.route_sharing_policy == RouteSharingPolicy::kLongFormVideo &&
                         config.category == AudioSessionCategory::kPlayback;
  const AVAudioSessionRouteSharingPolicy policy =
      long_form ? AVAudioSessionRouteSharingPolicyLongFormVideo
                : AVAudioSessionRouteSharingPolicyDefault;
  const BOOL ok = [session setCategory:CategoryName(config.category)
                                  mode:ModeName(config.mode)
                    routeSharingPolicy:policy
                               options:0
                                 error:&error];
#else
  const BOOL ok = [session setCategory:CategoryName(config.category)
                                  mode:ModeName(config.mode)
                               options:0
                                 error:&error];
#endif
  if (!ok) {
    return FromError("setCategory", error);
  }
  return absl::OkStatus();
}

absl::Status AvAudioSessionBackend::SetActive(bool active) {
  NSError* error = nil;
  const AVAudioSessionSetActiveOptions options =
      active ? 0 : AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation;
  if (![[AVAudioSession sharedInstance] setActive:active withOptions:options error:&error]) {
    return FromError("setActive", error);
  }
  return absl::OkStatus();
}

}
