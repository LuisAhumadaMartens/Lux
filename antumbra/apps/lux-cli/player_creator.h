#ifndef ANTUMBRA_APPS_LUX_CLI_PLAYER_CREATOR_H_
#define ANTUMBRA_APPS_LUX_CLI_PLAYER_CREATOR_H_

#include <memory>
#include <string>
#include <string_view>

#include "lux/cli/args.h"
#include "umbra/player/player.h"

namespace lux::cli {

class PlayerCreator {
 public:
  PlayerCreator() = default;
  PlayerCreator(const PlayerCreator&) = delete;
  PlayerCreator& operator=(const PlayerCreator&) = delete;
  virtual ~PlayerCreator() = default;

  [[nodiscard]] virtual std::string CheckPaths(
      const Options& options, std::string_view source_url) const = 0;
  [[nodiscard]] virtual std::unique_ptr<umbra::player::Player> Create(
      umbra::player::PlayerOptions player_options, const Options& options) = 0;
  [[nodiscard]] virtual bool Finish() = 0;
};

[[nodiscard]] std::unique_ptr<PlayerCreator> MakePlayerCreator();

}

#endif
