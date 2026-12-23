#include "penumbra/android/thread_codec_sequence.h"

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace penumbra::android {

struct ThreadCodecSequence::State {
  std::mutex mutex;
  std::condition_variable wake;
  std::deque<Task> tasks;
  bool stopping = false;
};

ThreadCodecSequence::ThreadCodecSequence()
    : state_(std::make_shared<State>()), worker_([state = state_] {
        std::unique_lock lock(state->mutex);
        while (true) {
          state->wake.wait(
              lock, [&] { return state->stopping || !state->tasks.empty(); });
          if (state->tasks.empty()) {
            return;
          }
          {
            Task task = std::move(state->tasks.front());
            state->tasks.pop_front();
            lock.unlock();
            std::move(task)();
          }
          lock.lock();
        }
      }) {}

ThreadCodecSequence::~ThreadCodecSequence() {
  {
    const std::scoped_lock lock(state_->mutex);
    state_->stopping = true;
  }
  state_->wake.notify_all();
  if (worker_.get_id() == std::this_thread::get_id()) {
    worker_.detach();
  } else {
    worker_.join();
  }
}

void ThreadCodecSequence::Post(Task task) {
  {
    const std::scoped_lock lock(state_->mutex);
    state_->tasks.push_back(std::move(task));
  }
  state_->wake.notify_all();
}

void ThreadCodecSequence::Run(Task task) {
  if (worker_.get_id() == std::this_thread::get_id()) {
    std::move(task)();
    return;
  }
  std::mutex done_mutex;
  std::condition_variable done_wake;
  bool done = false;
  Post([&, task = std::move(task)]() mutable {
    std::move(task)();
    const std::scoped_lock lock(done_mutex);
    done = true;
    done_wake.notify_all();
  });
  std::unique_lock lock(done_mutex);
  done_wake.wait(lock, [&] { return done; });
}

}
