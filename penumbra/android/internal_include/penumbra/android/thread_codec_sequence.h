#ifndef PENUMBRA_ANDROID_THREAD_CODEC_SEQUENCE_H_
#define PENUMBRA_ANDROID_THREAD_CODEC_SEQUENCE_H_

#include <memory>
#include <thread>

#include "penumbra/android/codec_platform.h"

namespace penumbra::android {

class ThreadCodecSequence final : public CodecSequence {
 public:
  ThreadCodecSequence();
  ThreadCodecSequence(const ThreadCodecSequence&) = delete;
  ThreadCodecSequence& operator=(const ThreadCodecSequence&) = delete;
  ~ThreadCodecSequence() override;

  void Post(Task task) override;
  void Run(Task task) override;

 private:
  struct State;

  std::shared_ptr<State> state_;
  std::thread worker_;
};

}

#endif
