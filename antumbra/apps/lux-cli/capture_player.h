#ifndef ANTUMBRA_APPS_LUX_CLI_CAPTURE_PLAYER_H_
#define ANTUMBRA_APPS_LUX_CLI_CAPTURE_PLAYER_H_

#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "lux/cli/args.h"
#include "pcm_capture.h"
#include "penumbra/desktop/desktop_port.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"
#include "video_digest_capture.h"

namespace lux::cli {

class CapturePlayer {
 public:
  static std::string CheckPaths(const Options& options,
                                std::string_view source_url) {
    std::string error =
        PcmCapture::CheckPaths(options.pcm_capture_path, options.evidence_path);
    if (error.empty()) {
      error = VideoDigestCapture::CheckPaths(options, source_url);
    }
    return error;
  }

  std::unique_ptr<umbra::player::Player> Create(
      umbra::player::PlayerOptions options,
      const std::optional<std::string>& pcm_path,
      const std::optional<std::string>& video_digest_path) {
    if (!pcm_.Open(pcm_path) || !video_digests_.Open(video_digest_path)) {
      return nullptr;
    }
    if (!pcm_.IsOpen() && !video_digests_.IsOpen()) {
      return umbra::player::Player::Create(std::move(options));
    }
    penumbra::desktop::DesktopPortOptions desktop;
    desktop.headless = true;
    desktop.headless_display = {.width = options.headless_display_width,
                                .height = options.headless_display_height};
    desktop.ca_bundle_path = options.ca_bundle_path;
    pcm_.Attach(desktop);
    video_digests_.Attach(desktop);
    auto port = penumbra::desktop::CreatePort(std::move(desktop));
    if (!port.ok()) {
      std::cerr << port.status() << '\n';
      return nullptr;
    }
    return umbra::player::internal::PlayerAccess::CreateWithPort(
        std::move(options), *std::move(port));
  }

  bool Finish() {
    const bool pcm_written = pcm_.Finish();
    const bool video_digests_written = video_digests_.Finish();
    return pcm_written && video_digests_written;
  }

 private:
  PcmCapture pcm_;
  VideoDigestCapture video_digests_;
};

}

#endif
