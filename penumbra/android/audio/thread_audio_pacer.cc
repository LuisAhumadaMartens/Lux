#include "penumbra/android/thread_audio_pacer.h"

#include <chrono>
#include <mutex>
#include <thread>
#include <utility>

#ifdef __ANDROID__
#include <sys/resource.h>
#endif

#include "penumbra/android/audio_platform.h"

namespace penumbra::android {
namespace {

#ifdef __ANDROID__
constexpr int kAudioThreadNiceness = -16;
#endif

void RaisePriority() {
#ifdef __ANDROID__
  static_cast<void>(setpriority(PRIO_PROCESS, 0, kAudioThreadNiceness));
#endif
}

}

ThreadAudioPacer::~ThreadAudioPacer() { Stop(); }

void ThreadAudioPacer::Start(Tick tick) {
  Stop();
  {
    const std::scoped_lock lock(mutex_);
    stopping_ = false;
  }
  worker_ = std::thread([this, tick = std::move(tick)]() mutable {
    RaisePriority();
    std::unique_lock lock(mutex_);
    while (!stopping_) {
      lock.unlock();
      const auto delay = std::chrono::microseconds(tick().InMicroseconds());
      lock.lock();
      wake_.wait_for(lock, delay, [this] { return stopping_; });
    }
  });
}

void ThreadAudioPacer::Stop() {
  {
    const std::scoped_lock lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
}

}
