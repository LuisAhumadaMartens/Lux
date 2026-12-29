#ifndef ANTUMBRA_APPS_LUX_CLI_PCM_CAPTURE_H_
#define ANTUMBRA_APPS_LUX_CLI_PCM_CAPTURE_H_

#include <array>
#include <bit>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include "absl/status/statusor.h"
#include "penumbra/desktop/audio/paced_audio_sink.h"
#include "penumbra/desktop/desktop_port.h"
#include "penumbra/interface/components.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/stream_info.h"
#include "tools/path_validation.h"
#include "umbra/player/player.h"
#include "umbra/player/player_access.h"

namespace lux::cli {

class PcmCapture {
  static constexpr std::size_t kFrames = 1024;

 public:
  static std::string CheckPaths(
      const std::optional<std::string>& capture_path,
      const std::optional<std::string>& evidence_path) {
    if (!capture_path) {
      return {};
    }
    std::filesystem::path capture;
    try {
      capture = tools::ValidatePath(tools::ValidateName(*capture_path), true);
    } catch (const std::runtime_error& error) {
      return std::string("invalid PCM capture path: ") + error.what();
    }
    if (!evidence_path) {
      return {};
    }
    std::error_code error;
    if (std::filesystem::equivalent(capture, *evidence_path, error) ||
        capture == std::filesystem::weakly_canonical(*evidence_path, error)) {
      return "PCM capture and evidence must use different files";
    }
    return {};
  }

  std::unique_ptr<umbra::player::Player> CreatePlayer(
      umbra::player::PlayerOptions options,
      const std::optional<std::string>& capture_path) {
    if (!capture_path) {
      return umbra::player::Player::Create(std::move(options));
    }
    stream_.open(tools::ValidatePath(tools::ValidateName(*capture_path), true),
                 std::ios::binary | std::ios::trunc);
    if (!stream_) {
      std::cerr << "cannot open the PCM capture\n";
      return nullptr;
    }
    penumbra::desktop::DesktopPortOptions desktop;
    desktop.headless = true;
    desktop.headless_display = {.width = options.headless_display_width,
                                .height = options.headless_display_height};
    desktop.ca_bundle_path = options.ca_bundle_path;
    desktop.audio_sink_factory =
        [this]() -> absl::StatusOr<std::unique_ptr<penumbra::AudioSink>> {
      penumbra::desktop::PacedAudioSinkOptions paced;
      paced.period_frames = kFrames;
      paced.capture = [this](const penumbra::AudioInfo& format,
                             std::span<const float> samples) {
        Write(format, samples);
      };
      return std::make_unique<penumbra::desktop::PacedAudioSink>(
          std::move(paced));
    };
    auto port = penumbra::desktop::CreatePort(std::move(desktop));
    if (!port.ok()) {
      std::cerr << port.status() << '\n';
      return nullptr;
    }
    return umbra::player::internal::PlayerAccess::CreateWithPort(
        std::move(options), *std::move(port));
  }

  bool Finish() {
    if (!stream_.is_open()) {
      return true;
    }
    stream_.close();
    if (!stream_) {
      std::cerr << "cannot write the 48 kHz stereo PCM capture\n";
    }
    return stream_.good();
  }

 private:
  void Write(const penumbra::AudioInfo& format,
             std::span<const float> samples) {
    const std::scoped_lock lock(mutex_);
    if (format.sample_rate != 48000 ||
        (format.channel_count != 1 && format.channel_count != 2)) {
      stream_.setstate(std::ios::failbit);
      return;
    }
    if (format.channel_count == 1) {
      std::array<float, kFrames * 2> stereo{};
      for (std::size_t i = 0; i < kFrames; ++i) {
        const std::size_t left = 2 * i;
        stereo.at(left) = samples[i];
        stereo.at(left + 1) = samples[i];
      }
      WriteStereo(stereo);
      return;
    }
    WriteStereo(samples);
  }

  void WriteStereo(std::span<const float> samples) {
    static_assert(std::endian::native == std::endian::little);
    stream_.write(reinterpret_cast<const char*>(samples.data()),
                  static_cast<std::streamsize>(samples.size_bytes()));
  }

  std::ofstream stream_;
  std::mutex mutex_;
};

}

#endif
