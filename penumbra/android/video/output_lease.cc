#include "penumbra/android/output_lease.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "penumbra/android/codec_platform.h"

namespace penumbra::android {

OutputLease::OutputLease(std::shared_ptr<CodecSequence> sequence,
                         std::weak_ptr<LeaseTarget> target, uint64_t epoch,
                         int32_t index)
    : sequence_(std::move(sequence)),
      target_(std::move(target)),
      epoch_(epoch),
      index_(index) {}

OutputLease::~OutputLease() { Release(std::nullopt); }

void OutputLease::Render(int64_t render_time_ns) const {
  Release(render_time_ns);
}

void OutputLease::Release(std::optional<int64_t> render_time_ns) const {
  if (released_.exchange(true)) {
    return;
  }
  sequence_->Post(
      [target = target_, epoch = epoch_, index = index_, render_time_ns] {
        if (const auto alive = target.lock()) {
          alive->ReleaseLease(epoch, index, render_time_ns);
        }
      });
}

}
