#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "lux/cli/args.h"
#include "player_creator.h"
#include "umbra/player/player.h"

namespace lux::cli {
namespace {

class PlainPlayerCreator final : public PlayerCreator {
 public:
  [[nodiscard]] std::string CheckPaths(
      const Options& options,
      [[maybe_unused]] std::string_view source_url) const override {
    if (options.pcm_capture_path || options.video_digest_capture_path) {
      return "this player cannot capture; run lux-cli-capture from a build "
             "with tests";
    }
    if (options.wall_clock_offset_ms) {
      return "this player cannot offset its clock; run lux-cli-capture from a "
             "build with tests";
    }
    return {};
  }

  [[nodiscard]] std::unique_ptr<umbra::player::Player> Create(
      umbra::player::PlayerOptions player_options,
      [[maybe_unused]] const Options& options) override {
    return umbra::player::Player::Create(std::move(player_options));
  }

  [[nodiscard]] bool Finish() override { return true; }
};

}

std::unique_ptr<PlayerCreator> MakePlayerCreator() {
  return std::make_unique<PlainPlayerCreator>();
}

}
