#ifndef PENUMBRA_APPLE_VIDEO_OUTPUT_H_
#define PENUMBRA_APPLE_VIDEO_OUTPUT_H_

#include <CoreFoundation/CoreFoundation.h>

#include <memory>

#include "absl/status/status.h"

namespace penumbra::apple {

class VideoOutput final {
 public:
  VideoOutput();
  VideoOutput(const VideoOutput&) = delete;
  VideoOutput& operator=(const VideoOutput&) = delete;
  ~VideoOutput();

  absl::Status SetHost(void* host_layer);
  void Show(CFTypeRef content_layer);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}

#endif
