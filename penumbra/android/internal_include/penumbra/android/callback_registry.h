#ifndef PENUMBRA_ANDROID_CALLBACK_REGISTRY_H_
#define PENUMBRA_ANDROID_CALLBACK_REGISTRY_H_

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace penumbra::android {

template <typename Target>
class CallbackRegistry {
 public:
  [[nodiscard]] int64_t Add(std::weak_ptr<Target> target) {
    const std::scoped_lock lock(mutex_);
    const int64_t id = ++last_id_;
    targets_.emplace(id, std::move(target));
    return id;
  }

  [[nodiscard]] std::shared_ptr<Target> Find(int64_t id) const {
    const std::scoped_lock lock(mutex_);
    const auto found = targets_.find(id);
    return found == targets_.end() ? nullptr : found->second.lock();
  }

  void Remove(int64_t id) {
    const std::scoped_lock lock(mutex_);
    targets_.erase(id);
  }

 private:
  mutable std::mutex mutex_;
  std::unordered_map<int64_t, std::weak_ptr<Target>> targets_;
  int64_t last_id_ = 0;
};

}

#endif
