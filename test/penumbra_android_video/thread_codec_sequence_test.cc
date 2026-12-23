#include "penumbra/android/thread_codec_sequence.h"

#include <future>
#include <memory>
#include <thread>
#include <vector>

#include "gtest/gtest.h"

namespace penumbra::android {
namespace {

TEST(ThreadCodecSequenceTest, RunWaitsForEarlierTasksInOrder) {
  ThreadCodecSequence sequence;
  std::vector<int> order;
  sequence.Post([&order] { order.push_back(1); });
  sequence.Post([&order] { order.push_back(2); });
  sequence.Run([&order] { order.push_back(3); });
  EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
}

TEST(ThreadCodecSequenceTest, RunsNestedWorkInlineOnItsOwnThread) {
  ThreadCodecSequence sequence;
  std::thread::id outer;
  std::thread::id inner;
  sequence.Run([&] {
    outer = std::this_thread::get_id();
    sequence.Run([&] { inner = std::this_thread::get_id(); });
  });
  EXPECT_EQ(outer, inner);
  EXPECT_NE(outer, std::this_thread::get_id());
}

TEST(ThreadCodecSequenceTest, FinishesPostedTasksBeforeItIsDestroyed) {
  int ran = 0;
  {
    ThreadCodecSequence sequence;
    for (int index = 0; index < 100; ++index) {
      sequence.Post([&ran] { ++ran; });
    }
  }
  EXPECT_EQ(ran, 100);
}

TEST(ThreadCodecSequenceTest, CanBeDestroyedByItsOwnLastTask) {
  auto sequence = std::make_shared<ThreadCodecSequence>();
  std::promise<void> done;
  auto finished = done.get_future();
  std::promise<void> handed_over;
  auto ready = handed_over.get_future();
  sequence->Post([held = sequence, &ready, &done]() mutable {
    ready.wait();
    held.reset();
    done.set_value();
  });
  sequence.reset();
  handed_over.set_value();
  finished.wait();
}

}
}
