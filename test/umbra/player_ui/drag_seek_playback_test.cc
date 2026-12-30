#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "umbra/base/tick_clock.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"
#include "umbra/player_ui/player_ui_adapter.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/input.h"
#include "umbra/ui/types.h"

namespace umbra::player_ui {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr double kFrameUs = 40'000;
constexpr double kDurationUs = 12'000'000;

class TaskQueue {
 public:
  void Post(std::function<void()> task, std::chrono::microseconds delay) {
    const std::scoped_lock lock(mutex_);
    tasks_.emplace(Clock::now() + delay, std::move(task));
    wake_.notify_one();
  }

  [[nodiscard]] bool RunsOnCurrentSequence() const {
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

  void Wait(Clock::time_point deadline) {
    std::unique_lock lock(mutex_);
    if (!tasks_.empty() && tasks_.begin()->first < deadline) {
      deadline = tasks_.begin()->first;
    }
    wake_.wait_until(lock, deadline);
  }

 private:
  const std::thread::id sequence_ = std::this_thread::get_id();
  std::mutex mutex_;
  std::condition_variable wake_;
  std::multimap<Clock::time_point, std::function<void()>> tasks_;
};

class DragSeekPlaybackTest : public ::testing::Test {
 protected:
  void SetUp() override {
    player::PlayerOptions options;
    options.headless = true;
    options.post_task = [this](std::function<void()> task,
                               std::chrono::microseconds delay) {
      queue_.Post(std::move(task), delay);
    };
    options.runs_on_sequence = [this] {
      return queue_.RunsOnCurrentSequence();
    };
    options.on_events_available = [this] { queue_.Post([] {}, {}); };
    options.evidence_sink = [this](std::string_view line) {
      const std::scoped_lock lock(evidence_mutex_);
      evidence_.emplace_back(line);
    };
    player_ = player::Player::Create(std::move(options));
    ASSERT_NE(player_, nullptr);
    player_->set_src(LUX_DRAG_SEEK_CLIP);
    player_->Load();
    player_->Play([](const player::PlayResult&) {});
    ASSERT_TRUE(PumpUntil([this] { return player_->current_time() > 0.5; }));
    adapter_ = std::make_unique<PlayerUiAdapter>(*player_);
    ui::UiDriver::Options driver_options;
    driver_options.post_delayed_task = [this](std::function<void()> task,
                                              ui::Micros delay_us) {
      queue_.Post(std::move(task), std::chrono::microseconds(delay_us));
    };
    driver_ = std::make_unique<ui::UiDriver>(
        base::GetDefaultTickClock(), *adapter_, std::move(driver_options));
    Pump(milliseconds(50));
  }

  void TearDown() override {
    driver_.reset();
    adapter_.reset();
    player_.reset();
  }

  static double Fraction(int frame) {
    return (frame + 0.5) * kFrameUs / kDurationUs;
  }

  void Drag(const ui::Intent& intent) { driver_->Dispatch(intent); }

  static int Field(std::string_view line, const std::string& name) {
    const std::string marker = "\"" + name + "\":";
    int value = -1;
    const std::size_t at = line.find(marker);
    if (at != std::string_view::npos) {
      const std::string_view text = line.substr(at + marker.size());
      std::from_chars(text.begin(), text.end(), value);
    }
    return value;
  }

  int NewestSeekTicket() {
    int ticket = 0;
    for (const std::string& line : Evidence()) {
      if (line.find(R"("kind":"seek")") != std::string::npos) {
        ticket = std::max(ticket, Field(line, "ticket"));
      }
    }
    return ticket;
  }

  std::vector<int> Shown(int first_ticket) {
    std::vector<int> frames;
    for (const std::string& line : Evidence()) {
      if (line.find(R"("video_presented")") != std::string::npos &&
          Field(line, "ticket") >= first_ticket) {
        frames.push_back(Field(line, "frame"));
      }
    }
    return frames;
  }

  bool PumpUntilShown(int first_ticket, int frame) {
    return PumpUntil([this, first_ticket, frame] {
      const std::vector<int> shown = Shown(first_ticket);
      return !shown.empty() && shown.back() == frame;
    });
  }

  void Pump(milliseconds duration) {
    const Clock::time_point end = Clock::now() + duration;
    while (Clock::now() < end) {
      queue_.RunReady();
      player_->DispatchEvents();
      queue_.Wait(end);
    }
  }

  bool PumpUntil(const std::function<bool()>& done) {
    const Clock::time_point end = Clock::now() + std::chrono::seconds(20);
    while (!done()) {
      if (Clock::now() >= end) {
        return false;
      }
      Pump(milliseconds(5));
    }
    return true;
  }

  std::vector<std::string> Evidence() {
    const std::scoped_lock lock(evidence_mutex_);
    return evidence_;
  }

  TaskQueue queue_;
  std::mutex evidence_mutex_;
  std::vector<std::string> evidence_;
  std::unique_ptr<player::Player> player_;
  std::unique_ptr<PlayerUiAdapter> adapter_;
  std::unique_ptr<ui::UiDriver> driver_;
};

TEST_F(DragSeekPlaybackTest, ASlowDragShowsOnlyTheFramesAtThePointer) {
  const int drag = NewestSeekTicket() + 2;
  Drag(ui::ScrubBegin{.fraction = Fraction(89)});
  Drag(ui::ScrubMove{.fraction = Fraction(90)});
  std::set<int> requested{90};
  ASSERT_TRUE(PumpUntilShown(drag, 90));
  for (const int frame : {97, 100, 112, 149, 150, 127, 77, 50, 49, 260}) {
    requested.insert(frame);
    Drag(ui::ScrubMove{.fraction = Fraction(frame)});
    ASSERT_TRUE(PumpUntilShown(drag, frame)) << "frame " << frame;
  }
  const std::size_t held = Shown(drag).size();
  Pump(milliseconds(300));
  EXPECT_EQ(Shown(drag).size(), held) << "playback ran on during the drag";
  for (const int frame : Shown(drag)) {
    EXPECT_TRUE(requested.contains(frame)) << "showed frame " << frame;
  }
  EXPECT_FALSE(player_->paused());

  const int release = NewestSeekTicket() + 1;
  Drag(ui::ScrubEnd{});
  ASSERT_TRUE(PumpUntil([this, release] {
    const std::vector<int> shown = Shown(release);
    return !shown.empty() && shown.back() >= 265;
  }));
  EXPECT_TRUE(std::ranges::is_sorted(Shown(release)));
  EXPECT_GE(Shown(release).front(), 260);
}

TEST_F(DragSeekPlaybackTest, AContinuousDragKeepsShowingPictures) {
  const int drag = NewestSeekTicket() + 2;
  std::set<int> requested;
  Drag(ui::ScrubBegin{.fraction = Fraction(60)});
  int frame = 60;
  const Clock::time_point end = Clock::now() + milliseconds(1500);
  while (Clock::now() < end) {
    frame = std::min(frame + 1, 290);
    requested.insert(frame);
    Drag(ui::ScrubMove{.fraction = Fraction(frame)});
    Pump(milliseconds(1));
  }
  const std::vector<int> shown = Shown(drag);
  EXPECT_GE(shown.size(), 8U);
  for (const int picture : shown) {
    EXPECT_TRUE(requested.contains(picture)) << "showed frame " << picture;
  }
  Drag(ui::ScrubEnd{});
  ASSERT_TRUE(PumpUntilShown(drag, frame));
}

}
}
