#include <memory>

#include "umbra/pipeline/fallback_source.h"

namespace umbra::pipeline {

std::shared_ptr<FallbackSlot> CreateFallbackSlot(
    std::shared_ptr<penumbra::FallbackDemuxerProvider> provider,
    std::shared_ptr<base::SequencedTaskRunner> runner,
    std::shared_ptr<const penumbra::CapabilityProvider> capabilities) {
  static_cast<void>(provider);
  static_cast<void>(runner);
  static_cast<void>(capabilities);
  return nullptr;
}

}
