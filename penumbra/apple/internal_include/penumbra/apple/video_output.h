#ifndef PENUMBRA_APPLE_VIDEO_OUTPUT_H_
#define PENUMBRA_APPLE_VIDEO_OUTPUT_H_

#include <CoreFoundation/CoreFoundation.h>

#include <memory>

#include "absl/status/status.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {

void SetVideoLayerRotation(CFTypeRef content_layer, VideoRotation rotation);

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
