#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "lux/cli/args.h"
#include "pcm_capture.h"
#include "penumbra/desktop/desktop_port.h"
#include "player_creator.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "video_digest_capture.h"

namespace lux::cli {
namespace {

class CapturePlayerCreator final : public PlayerCreator {
 public:
  [[nodiscard]] std::string CheckPaths(
      const Options& options, std::string_view source_url) const override {
    std::string error =
        PcmCapture::CheckPaths(options.pcm_capture_path, options.evidence_path);
    if (error.empty()) {
      error = VideoDigestCapture::CheckPaths(options, source_url);
    }
    return error;
  }

  [[nodiscard]] std::unique_ptr<umbra::player::Player> Create(
      umbra::player::PlayerOptions player_options,
      const Options& options) override {
    if (!pcm_.Open(options.pcm_capture_path) ||
        !video_digests_.Open(options.video_digest_capture_path)) {
      return nullptr;
    }
    if (!pcm_.IsOpen() && !video_digests_.IsOpen() &&
        !options.wall_clock_offset_ms) {
      return umbra::player::Player::Create(std::move(player_options));
    }
    penumbra::desktop::DesktopPortOptions desktop;
    desktop.headless = true;
    desktop.headless_display = {
        .width = player_options.headless_display_width,
        .height = player_options.headless_display_height};
    desktop.ca_bundle_path = player_options.ca_bundle_path;
    pcm_.Attach(desktop);
    video_digests_.Attach(desktop);
    auto port = penumbra::desktop::CreatePort(std::move(desktop));
    if (!port.ok()) {
      std::cerr << port.status() << '\n';
      return nullptr;
    }
    std::function<absl::Time()> wall_clock;
    if (options.wall_clock_offset_ms) {
      wall_clock = [offset =
                        absl::Milliseconds(*options.wall_clock_offset_ms)] {
        return absl::Now() + offset;
      };
    }
    return umbra::player::internal::PlayerAccess::CreateWithPort(
        std::move(player_options), *std::move(port), std::move(wall_clock));
  }

  [[nodiscard]] bool Finish() override {
    const bool pcm_written = pcm_.Finish();
    const bool video_digests_written = video_digests_.Finish();
    return pcm_written && video_digests_written;
  }

 private:
  PcmCapture pcm_;
  VideoDigestCapture video_digests_;
};

}

std::unique_ptr<PlayerCreator> MakePlayerCreator() {
  return std::make_unique<CapturePlayerCreator>();
}

}
