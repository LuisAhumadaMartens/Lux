#ifndef PENUMBRA_ANDROID_OUTPUT_LEASE_H_
#define PENUMBRA_ANDROID_OUTPUT_LEASE_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

#include "penumbra/android/codec_platform.h"

namespace penumbra::android {

class LeaseTarget {
 public:
  virtual ~LeaseTarget() = default;
  virtual void ReleaseLease(uint64_t epoch, int32_t index,
                            std::optional<int64_t> render_time_ns) = 0;
};

class OutputLease {
 public:
  OutputLease(std::shared_ptr<CodecSequence> sequence,
              std::weak_ptr<LeaseTarget> target, uint64_t epoch, int32_t index);
  OutputLease(const OutputLease&) = delete;
  OutputLease& operator=(const OutputLease&) = delete;
  ~OutputLease();

  void Render(int64_t render_time_ns) const;

 private:
  void Release(std::optional<int64_t> render_time_ns) const;

  const std::shared_ptr<CodecSequence> sequence_;
  const std::weak_ptr<LeaseTarget> target_;
  const uint64_t epoch_;
  const int32_t index_;
  mutable std::atomic<bool> released_ = false;
};

}

#endif
