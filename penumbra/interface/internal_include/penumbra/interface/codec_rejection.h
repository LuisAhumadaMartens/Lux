#ifndef PENUMBRA_INTERFACE_CODEC_REJECTION_H_
#define PENUMBRA_INTERFACE_CODEC_REJECTION_H_

#include <string_view>

#include "absl/status/status.h"
#include "absl/strings/cord.h"

namespace penumbra {

inline constexpr std::string_view kStartupVideoRejectionPayload =
    "type.lux.cat/playback/startup-video-rejection";

inline absl::Status StartupVideoRejection(absl::Status status) {
  status.SetPayload(kStartupVideoRejectionPayload, absl::Cord("1"));
  return status;
}

}

#endif
