#include <chrono>
#include <cstddef>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "antumbra/apps/lux-cli/playback_loop.h"
#include "antumbra/apps/lux-cli/task_queue.h"
#include "umbra/observability/category.h"
#include "umbra/observability/trace.h"
#include "umbra/player/observability.h"
#include "umbra/player/player.h"
#include "umbra/player/settings.h"

namespace {

std::vector<std::string> EveryCategory() {
  std::vector<std::string> names;
  names.reserve(umbra::observability::kCategoryCount);
  for (std::size_t index = 0; index < umbra::observability::kCategoryCount;
       ++index) {
    names.emplace_back(umbra::observability::CategoryName(
        static_cast<umbra::observability::Category>(index)));
  }
  return names;
}

int Play(const std::string& url) {
  lux::cli::TaskQueue queue;
  umbra::player::PlayerOptions options;
  options.headless = true;
  options.log_sink = [](const umbra::player::LogRecord& record) {
    std::cerr << record.message;
    for (const auto& [name, value] : record.fields) {
      std::cerr << ' ' << name << '=' << value;
    }
    std::cerr << '\n';
  };
  options.trace_sink = [](const umbra::player::TraceRecord& record) {
    std::cerr << record.name << ' ' << record.value << '\n';
  };
  options.post_task = [&queue](std::function<void()> task,
                               std::chrono::microseconds delay) {
    queue.Post(std::move(task), delay);
  };
  options.runs_on_sequence = [&queue] { return queue.RunsOnCurrentSequence(); };
  options.on_events_available = [&queue] { queue.Post([] {}, {}); };
  std::unique_ptr<umbra::player::Player> player =
      umbra::player::Player::Create(std::move(options));
  if (!player) {
    std::cerr << "could not create player\n";
    return 1;
  }
  const std::vector<std::pair<std::string, umbra::player::SettingValue>>
      settings = {
          {"decode.prefer_hardware", std::string("never")},
          {"observability.log.level", std::string("verbose")},
          {"observability.log.categories", EveryCategory()},
          {"observability.trace.categories", EveryCategory()},
      };
  for (const auto& [key, value] : settings) {
    if (player->settings().Set(key, value)) {
      std::cerr << "could not set " << key << '\n';
      return 2;
    }
  }
  player->set_src(url);
  player->Load();
  const int exit_code = lux::cli::RunPlaybackLoop(
      *player, queue, std::nullopt, false, [] { return true; }, std::cerr);
  player.reset();
  queue.RunReady();
  return exit_code;
}

}

int main(int argc, char** argv) noexcept {
  try {
    const std::span<char*> arguments(argv, static_cast<std::size_t>(argc));
    if (arguments.size() != 2) {
      std::cerr << "usage: lux_key_redaction_player <url>\n";
      return 2;
    }
    const int exit_code = Play(arguments.back());
    std::cout << "log_floor " << LUX_LOG_FLOOR_LEVEL << '\n'
              << umbra::observability::FormatTrace(
                     umbra::observability::DumpTrace());
    return exit_code;
  } catch (...) {
    std::cerr << "unexpected key redaction player failure\n";
    return 1;
  }
}
