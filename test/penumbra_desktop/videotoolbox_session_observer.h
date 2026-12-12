#ifndef TEST_PENUMBRA_DESKTOP_VIDEOTOOLBOX_SESSION_OBSERVER_H_
#define TEST_PENUMBRA_DESKTOP_VIDEOTOOLBOX_SESSION_OBSERVER_H_

#include <cstddef>

namespace penumbra::desktop::decode_test {

struct SessionCounts {
  size_t created;
  size_t hardware;
};

[[nodiscard]] SessionCounts ObservedSessions();

}

#endif
