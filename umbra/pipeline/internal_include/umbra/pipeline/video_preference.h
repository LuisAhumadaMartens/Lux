#ifndef UMBRA_PIPELINE_VIDEO_PREFERENCE_H_
#define UMBRA_PIPELINE_VIDEO_PREFERENCE_H_

#include "umbra/settings/settings_keys.h"

namespace umbra::pipeline {

struct VideoPreference {
  settings::VideoPreferredRange range = settings::VideoPreferredRange::kAuto;
  settings::VideoPreferredCodec codec = settings::VideoPreferredCodec::kAuto;

  friend constexpr bool operator==(const VideoPreference&,
                                   const VideoPreference&) = default;
};

}

#endif
