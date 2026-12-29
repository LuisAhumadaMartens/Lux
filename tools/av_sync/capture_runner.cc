#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "../path_validation.h"
#include "absl/strings/numbers.h"
#include "caption_overlay.h"
#include "penumbra/desktop/av_sync_capture.h"
#include "penumbra/desktop/desktop_port.h"
#include "umbra/player/play_result.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"

namespace {

constexpr int32_t kMaxTimeout = 7200;

bool ParsePlaybackRate(std::string_view text, double& rate) {
  size_t position = 0;
  const auto consume_digits = [&] {
    const size_t start = position;
    while (position < text.size() && text[position] >= '0' &&
           text[position] <= '9') {
      ++position;
    }
    return position != start;
  };
  bool has_digits = consume_digits();
  if (position < text.size() && text[position] == '.') {
    ++position;
    has_digits = consume_digits() || has_digits;
  }
  if (!has_digits) {
    return false;
  }
  if (position < text.size() &&
      (text[position] == 'e' || text[position] == 'E')) {
    ++position;
    if (position < text.size() &&
        (text[position] == '+' || text[position] == '-')) {
      ++position;
    }
    if (!consume_digits()) {
      return false;
    }
  }
  return position == text.size() && absl::SimpleAtod(text, &rate) &&
         std::isfinite(rate) && rate > 0;
}

class TaskQueue final {
 public:
  void Post(std::function<void()> task, std::chrono::microseconds delay) {
    const std::scoped_lock lock(mutex_);
    tasks_.push({std::chrono::steady_clock::now() + delay, next_order_++,
                 std::move(task)});
    condition_.notify_one();
  }

  bool RunReady() {
    std::function<void()> task;
    {
      const std::scoped_lock lock(mutex_);
      if (tasks_.empty() ||
          tasks_.top().due > std::chrono::steady_clock::now()) {
        return false;
      }
      task = tasks_.top().task;
      tasks_.pop();
    }
    task();
    return true;
  }

  void Wait() {
    std::unique_lock lock(mutex_);
    condition_.wait_for(lock, std::chrono::milliseconds(2));
  }

 private:
  struct Entry {
    std::chrono::steady_clock::time_point due;
    uint64_t order = 0;
    std::function<void()> task;
  };

  struct Later {
    bool operator()(const Entry& left, const Entry& right) const {
      if (left.due != right.due) {
        return left.due > right.due;
      }
      return left.order > right.order;
    }
  };

  std::mutex mutex_;
  std::condition_variable condition_;
  std::priority_queue<Entry, std::vector<Entry>, Later> tasks_;
  uint64_t next_order_ = 0;
};

struct RateChange {
  double media_seconds = 0;
  double rate = 1;
  double capture_ms = 0;
};

void WriteRateChanges(std::ostream& output,
                      std::span<const RateChange> changes) {
  output << ",\n    \"rate_changes\": [";
  std::string_view separator;
  for (const auto& change : changes) {
    output << separator << R"({"media_seconds": )" << change.media_seconds
           << R"(, "rate": )" << change.rate << R"(, "capture_ms": )"
           << change.capture_ms << "}";
    separator = ", ";
  }
  output << "]";
}

bool WriteCapture(const std::filesystem::path& path,
                  const penumbra::desktop::AvSyncCapture& capture, double rate,
                  size_t caption_cues, std::span<const RateChange> changes) {
  const auto video = capture.Video();
  const auto audio = capture.Audio();
  const auto timing = capture.PresenterTiming();
  if (video.empty() || audio.empty() || capture.SampleRate() <= 0) {
    return false;
  }
  std::ofstream output(path);
  if (!output) {
    return false;
  }
  output << std::setprecision(17);
  output << R"({
  "schema": 1,
  "metadata": {
    "route": "headless desktop capture",
    "display": "offscreen GPU presenter",
    "playback_rate": )"
         << rate << R"(,
    "caption_cues": )"
         << caption_cues << R"(,
    "startup_capture_ms": )"
         << video.front().present_ms << R"(,
    "presenter_iterations": )"
         << timing.iterations << R"(,
    "presenter_frames": )"
         << timing.presented << R"(,
    "presenter_oversleep_p95_ms": )"
         << timing.oversleep_p95_ms << R"(,
    "presenter_oversleep_max_ms": )"
         << timing.oversleep_max_ms << R"(,
    "presenter_cost_p95_ms": )"
         << timing.present_cost_p95_ms << R"(,
    "presenter_cost_max_ms": )"
         << timing.present_cost_max_ms;
  if (!changes.empty()) {
    WriteRateChanges(output, changes);
  }
  output << R"(
  },
  "calibration": {"offset_ms": 0.0, "uncertainty_ms": 1.0},
  "frames": [
)";
  for (size_t index = 0; index < video.size(); ++index) {
    const auto& frame = video[index];
    output << "    {\"media_time_ms\": "
           << static_cast<double>(frame.media_time_us) / 1000.0
           << R"(, "present_ms": )" << frame.present_ms << R"(, "luma": )"
           << frame.luma << "}" << (index + 1 == video.size() ? "\n" : ",\n");
  }
  output << R"(  ],
  "audio": {
    "sample_rate_hz": )"
         << capture.SampleRate() << R"(,
    "first_sample_position": 0,
    "first_sample_capture_ms": )"
         << audio.front().capture_ms << R"(,
    "windows": [
)";
  for (size_t index = 0; index < audio.size(); ++index) {
    const auto& window = audio[index];
    output << R"(      {"sample_position": )" << window.sample_position
           << R"(, "capture_ms": )" << window.capture_ms << R"(, "level": )"
           << window.level;
    if (!changes.empty()) {
      output << R"(, "frame_count": )" << window.frame_count
             << R"(, "probe_level": )" << window.probe_level
             << R"(, "probe_max_step": )" << window.probe_max_step;
    }
    output << "}" << (index + 1 == audio.size() ? "\n" : ",\n");
  }
  output << R"(    ]
  }
}
)";
  return output.good();
}

struct CaptureArguments {
  bool require_gpu = false;
  std::optional<int32_t> output_sample_rate;
  double rate = 1.0;
  std::vector<RateChange> rate_changes;
  int32_t timeout_seconds = 30;
  const char* captions = nullptr;
  const char* clip = nullptr;
  const char* output = nullptr;
};

bool AppendRateChange(std::vector<RateChange>& changes, std::string_view media,
                      std::string_view rate) {
  RateChange change;
  if (!ParsePlaybackRate(media, change.media_seconds) ||
      !ParsePlaybackRate(rate, change.rate) ||
      (!changes.empty() &&
       changes.back().media_seconds >= change.media_seconds)) {
    std::cerr << "rate changes require increasing positive media times and "
                 "positive rates\n";
    return false;
  }
  changes.push_back(change);
  return true;
}

bool ParseTimeout(std::string_view value, int32_t& timeout_seconds) {
  return !value.empty() &&
         value.find_first_not_of("0123456789") == std::string_view::npos &&
         absl::SimpleAtoi(value, &timeout_seconds) && timeout_seconds >= 1 &&
         timeout_seconds <= kMaxTimeout;
}

std::optional<size_t> ReadCaptureOptions(std::span<char*> arguments,
                                         CaptureArguments& result) {
  size_t index = 1;
  bool rate_seen = false;
  bool timeout_seen = false;
  while (index < arguments.size()) {
    const std::string_view argument(arguments[index]);
    if (argument == "--require-gpu" && !result.require_gpu) {
      result.require_gpu = true;
      ++index;
    } else if (argument == "--output-48khz" &&
               !result.output_sample_rate.has_value()) {
      result.output_sample_rate = 48000;
      ++index;
    } else if (argument == "--rate" && !rate_seen &&
               index + 1 < arguments.size()) {
      const std::string_view value(arguments[index + 1]);
      if (!ParsePlaybackRate(value, result.rate)) {
        std::cerr << "invalid playback rate\n";
        return std::nullopt;
      }
      rate_seen = true;
      index += 2;
    } else if (argument == "--rate-change" && index + 2 < arguments.size()) {
      if (!AppendRateChange(result.rate_changes, arguments[index + 1],
                            arguments[index + 2])) {
        return std::nullopt;
      }
      index += 3;
    } else if (argument == "--captions" && result.captions == nullptr &&
               index + 1 < arguments.size()) {
      result.captions = arguments[index + 1];
      index += 2;
    } else if (argument == "--timeout" && !timeout_seen &&
               index + 1 < arguments.size()) {
      if (!ParseTimeout(arguments[index + 1], result.timeout_seconds)) {
        std::cerr << "invalid timeout\n";
        return std::nullopt;
      }
      timeout_seen = true;
      index += 2;
    } else {
      break;
    }
  }
  return index;
}

std::optional<CaptureArguments> ParseArguments(std::span<char*> arguments) {
  CaptureArguments result;
  const auto index = ReadCaptureOptions(arguments, result);
  if (!index.has_value()) {
    return std::nullopt;
  }
  if (arguments.size() - *index != 2 ||
      std::string_view(arguments[*index]).starts_with("--")) {
    std::cerr
        << "usage: av_sync_capture_runner [--require-gpu] [--rate "
           "<rate>] [--timeout <seconds>] [--captions <file.vtt>] "
           "[--output-48khz] [--rate-change <media-seconds> <rate>] <clip> "
           "<capture.json>\n";
    return std::nullopt;
  }
  result.clip = arguments[*index];
  result.output = arguments[*index + 1];
  return result;
}

bool ApplyDueRateChange(umbra::player::Player& player,
                        const penumbra::desktop::AvSyncCapture& capture,
                        std::span<RateChange>& pending) {
  if (pending.empty() ||
      player.current_time() < pending.front().media_seconds) {
    return true;
  }
  auto& change = pending.front();
  if (!player.set_playback_rate(change.rate) ||
      player.playback_rate() != change.rate) {
    std::cerr << "player rejected scheduled playback rate\n";
    return false;
  }
  change.capture_ms = capture.CaptureTimeMilliseconds();
  pending = pending.subspan(1);
  return true;
}

bool PlayAndCapture(umbra::player::Player& player, TaskQueue& tasks,
                    const penumbra::desktop::AvSyncCapture& capture,
                    std::span<RateChange> pending,
                    std::chrono::seconds timeout) {
  player.Play([](const umbra::player::PlayResult&) {});
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!player.ended() && !player.error().has_value() &&
         std::chrono::steady_clock::now() < deadline) {
    while (std::chrono::steady_clock::now() < deadline && tasks.RunReady()) {
    }
    player.DispatchEvents();
    if (!ApplyDueRateChange(player, capture, pending)) {
      return false;
    }
    tasks.Wait();
  }
  player.DispatchEvents();
  if (player.ended() && !pending.empty()) {
    std::cerr << "playback ended before all scheduled rate changes\n";
    return false;
  }
  return true;
}

std::optional<std::shared_ptr<lux::tools::CaptionOverlay>> LoadCaptions(
    const char* path,
    const std::shared_ptr<const penumbra::desktop::AvSyncCapture>& capture,
    double rate) {
  const auto captions_path = lux::tools::ValidatePath(path);
  const std::ifstream file(captions_path);
  std::ostringstream text;
  text << file.rdbuf();
  auto overlay = lux::tools::CaptionOverlay::Create(text.str(), capture, rate);
  if (!file || !overlay.ok()) {
    std::cerr << "could not load the captions: "
              << (overlay.ok() ? "unreadable file"
                               : overlay.status().ToString())
              << '\n';
    return std::nullopt;
  }
  return *std::move(overlay);
}

int RunCapture(int argc, char** argv) {
  auto arguments =
      ParseArguments(std::span<char*>(argv, static_cast<size_t>(argc)));
  if (!arguments.has_value()) {
    return 2;
  }
  const auto clip_path = lux::tools::ValidatePath(arguments->clip);
  const auto capture_path = lux::tools::ValidatePath(arguments->output, true);
  TaskQueue tasks;
  const std::thread::id main_thread = std::this_thread::get_id();
  umbra::player::PlayerOptions options;
  options.headless = true;
  options.post_task = [&tasks](std::function<void()> task,
                               std::chrono::microseconds delay) {
    tasks.Post(std::move(task), delay);
  };
  options.runs_on_sequence = [main_thread] {
    return std::this_thread::get_id() == main_thread;
  };
  auto capture = std::make_shared<penumbra::desktop::AvSyncCapture>(
      arguments->rate, !arguments->rate_changes.empty());
  penumbra::desktop::DesktopPortOptions port_options;
  port_options.headless = true;
  port_options.av_sync_capture = capture;
  port_options.av_sync_output_sample_rate = arguments->output_sample_rate;
  size_t caption_cues = 0;
  if (arguments->captions != nullptr) {
    auto overlay = LoadCaptions(arguments->captions, capture, arguments->rate);
    if (!overlay.has_value()) {
      return 1;
    }
    caption_cues = (*overlay)->CueCount();
    port_options.av_sync_overlay = *std::move(overlay);
  }
  auto port = penumbra::desktop::CreatePort(std::move(port_options));
  if (!port.ok()) {
    std::cerr << port.status() << '\n';
    return 1;
  }
  auto player = umbra::player::internal::PlayerAccess::CreateWithPort(
      std::move(options), std::move(*port));
  if (player == nullptr) {
    std::cerr << "could not create the capture player\n";
    return 1;
  }
  player->set_src("file://" + clip_path.generic_string());
  player->Load();
  if (!player->set_playback_rate(arguments->rate) ||
      player->playback_rate() != arguments->rate) {
    std::cerr << "player rejected playback rate\n";
    return 1;
  }
  if (!PlayAndCapture(*player, tasks, *capture, arguments->rate_changes,
                      std::chrono::seconds(arguments->timeout_seconds))) {
    return 1;
  }
  if (player->error().has_value()) {
    const std::string capture_failure = capture->Failure();
    if (!capture_failure.empty()) {
      if (arguments->require_gpu) {
        std::cerr << "desktop GPU capture is required but unavailable: "
                  << capture_failure << '\n';
        return 1;
      }
      std::cerr << "SKIP: desktop GPU capture is unavailable: "
                << capture_failure << '\n';
      return 77;
    }
    std::cerr << "playback failed: " << player->error()->message() << '\n';
    for (const auto& [key, value] : player->error()->detail().context) {
      std::cerr << key << ": " << value << '\n';
    }
    return 1;
  }
  if (!player->ended()) {
    std::cerr << "playback did not reach the end of the clip\n";
    return 1;
  }
  player.reset();
  if (!WriteCapture(capture_path, *capture, arguments->rate, caption_cues,
                    arguments->rate_changes)) {
    std::cerr << "capture did not contain video and audio observations\n";
    return 1;
  }
  return 0;
}

}

int main(int argc, char** argv) {
  try {
    return RunCapture(argc, argv);
  } catch (const std::exception& error) {
    std::cerr << "capture runner failed: " << error.what() << '\n';
    return 1;
  }
}
