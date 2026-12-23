#ifndef PENUMBRA_ANDROID_THREAD_AUDIO_PACER_H_
#define PENUMBRA_ANDROID_THREAD_AUDIO_PACER_H_

#include <condition_variable>
#include <mutex>
#include <thread>

#include "penumbra/android/audio_platform.h"

namespace penumbra::android {

class ThreadAudioPacer final : public AudioPacer {
 public:
  ThreadAudioPacer() = default;
  ThreadAudioPacer(const ThreadAudioPacer&) = delete;
  ThreadAudioPacer& operator=(const ThreadAudioPacer&) = delete;
  ~ThreadAudioPacer() override;

  void Start(Tick tick) override;
  void Stop() override;

 private:
  std::mutex mutex_;
  std::condition_variable wake_;
  bool stopping_ = false;
  std::thread worker_;
};

}

#endif
