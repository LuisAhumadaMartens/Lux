#include <chrono>
#include <condition_variable>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "umbra/player/media_state.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"

namespace {

class TaskQueue {
 public:
  void Post(std::function<void()> task, std::chrono::microseconds delay) {
    const std::scoped_lock lock(mutex_);
    tasks_.emplace(Clock::now() + delay, std::move(task));
    wake_.notify_one();
  }

  bool RunsOnCurrentSequence() const {
    return std::this_thread::get_id() == sequence_;
  }

  void RunReady() {
    for (;;) {
      std::function<void()> task;
      {
        const std::scoped_lock lock(mutex_);
        if (tasks_.empty() || tasks_.begin()->first > Clock::now()) {
          return;
        }
        task = std::move(tasks_.begin()->second);
        tasks_.erase(tasks_.begin());
      }
      task();
    }
  }

  void Wait() {
    std::unique_lock lock(mutex_);
    if (tasks_.empty()) {
      wake_.wait(lock);
    } else {
      wake_.wait_until(lock, tasks_.begin()->first);
    }
  }

 private:
  using Clock = std::chrono::steady_clock;
  const std::thread::id sequence_ = std::this_thread::get_id();
  std::mutex mutex_;
  std::condition_variable wake_;
  std::multimap<Clock::time_point, std::function<void()>> tasks_;
};

}

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: play_file <url>\n";
    return 2;
  }
  TaskQueue queue;
  umbra::player::PlayerOptions options;
  options.headless = true;
  options.post_task = [&queue](std::function<void()> task,
                               std::chrono::microseconds delay) {
    queue.Post(std::move(task), delay);
  };
  options.runs_on_sequence = [&queue] { return queue.RunsOnCurrentSequence(); };
  options.on_events_available = [&queue] { queue.Post([] {}, {}); };
  auto player = umbra::player::Player::Create(std::move(options));
  if (player == nullptr) {
    return 1;
  }

  player->set_src(argv[1]);
  player->Load();
  bool started = false;
  while (!player->ended() && !player->error().has_value()) {
    queue.RunReady();
    player->DispatchEvents();
    if (!started &&
        player->ready_state() >= umbra::player::ReadyState::kHaveMetadata) {
      started = true;
      player->Play([](const umbra::player::PlayResult&) {});
    }
    queue.Wait();
  }
  if (const auto error = player->error()) {
    std::cerr << error->message() << "\n";
    return 1;
  }
  std::cout << "played " << player->duration() << " seconds\n";
  return 0;
}
