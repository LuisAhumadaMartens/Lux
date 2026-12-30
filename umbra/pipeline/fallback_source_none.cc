#include <memory>

#include "penumbra/interface/fallback_demuxer.h"
#include "penumbra/interface/player.h"
#include "umbra/base/task_runner.h"
#include "umbra/pipeline/fallback_source.h"

namespace umbra::pipeline {

std::shared_ptr<FallbackSlot> CreateFallbackSlot(
    const std::shared_ptr<penumbra::FallbackDemuxerProvider>& provider,
    const std::shared_ptr<base::SequencedTaskRunner>& runner,
    const std::shared_ptr<const penumbra::CapabilityProvider>& capabilities) {
  static_cast<void>(provider);
  static_cast<void>(runner);
  static_cast<void>(capabilities);
  return nullptr;
}

}
