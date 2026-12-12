#ifndef TEST_PENUMBRA_DESKTOP_VIDEOTOOLBOX_SESSION_OBSERVER_H_
#define TEST_PENUMBRA_DESKTOP_VIDEOTOOLBOX_SESSION_OBSERVER_H_

#include <cstddef>

namespace penumbra::desktop::decode_test {

struct HevcSessionCounts {
  size_t created;
  size_t hardware;
};

[[nodiscard]] HevcSessionCounts ObservedHevcSessions();

}

#endif
