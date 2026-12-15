#ifndef PENUMBRA_APPLE_AVPLAYER_ERROR_H_
#define PENUMBRA_APPLE_AVPLAYER_ERROR_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "penumbra/interface/player.h"
#include "penumbra/interface/port_types.h"

namespace penumbra::apple {

struct AvPlayerErrorLink {
  std::string domain;
  int64_t code = 0;
};

struct AvPlayerErrorInfo {
  std::string description;
  std::vector<AvPlayerErrorLink> chain;
};

[[nodiscard]] PortError MapAvPlayerError(const AvPlayerErrorInfo& error,
                                         bool playback_started);

}

#endif
