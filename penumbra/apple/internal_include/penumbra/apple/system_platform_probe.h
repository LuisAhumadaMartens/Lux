#ifndef PENUMBRA_APPLE_SYSTEM_PLATFORM_PROBE_H_
#define PENUMBRA_APPLE_SYSTEM_PLATFORM_PROBE_H_

#include <cstdint>
#include <memory>

#include "penumbra/apple/capability_provider.h"
#include "penumbra/interface/stream_info.h"

namespace penumbra::apple {

class SystemPlatformProbe : public PlatformProbe {
 public:
  SystemPlatformProbe();

  [[nodiscard]] bool IsHardwareDecodeSupported(CodecId codec) const override;
  [[nodiscard]] DecodeSessionKind ProbeDecodeSession(
      const StreamInfo& stream) const override;
  [[nodiscard]] int32_t MaximumOutputChannels() const override;
  [[nodiscard]] bool EligibleForHdrPlayback() const override;
};

std::shared_ptr<const PlatformProbe> MakeSystemPlatformProbe();

}

#endif
