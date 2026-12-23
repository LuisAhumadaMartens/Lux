#include "penumbra/android/thread_audio_pacer.h"

#include <gtest/gtest.h>

#include <atomic>
#include <future>

#include "penumbra/interface/media_time.h"

namespace penumbra::android {
namespace {

TEST(ThreadAudioPacerTest, TicksUntilStopped) {
  std::atomic<int> ticks = 0;
  std::promise<void> third;
  ThreadAudioPacer pacer;
  pacer.Start([&ticks, &third] {
    if (++ticks == 3) {
      third.set_value();
    }
    return TimeDelta::FromMicroseconds(1);
  });
  third.get_future().wait();
  pacer.Stop();
  const int stopped_at = ticks;
  pacer.Stop();
  EXPECT_EQ(ticks, stopped_at);
}

TEST(ThreadAudioPacerTest, StopInterruptsALongWait) {
  std::promise<void> first;
  ThreadAudioPacer pacer;
  pacer.Start([&first] {
    first.set_value();
    return TimeDelta::FromMilliseconds(3'600'000);
  });
  first.get_future().wait();
  pacer.Stop();
}

}
}
