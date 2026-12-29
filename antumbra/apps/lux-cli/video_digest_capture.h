#ifndef ANTUMBRA_APPS_LUX_CLI_VIDEO_DIGEST_CAPTURE_H_
#define ANTUMBRA_APPS_LUX_CLI_VIDEO_DIGEST_CAPTURE_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "lux/cli/args.h"
#include "penumbra/desktop/desktop_port.h"
#include "penumbra/desktop/file_byte_stream_provider.h"
#include "penumbra/desktop/openssl_crypto_provider.h"
#include "penumbra/desktop/video/plane_layout.h"
#include "penumbra/interface/crypto_provider.h"
#include "penumbra/interface/decoded_frame.h"
#include "tools/path_validation.h"

namespace lux::cli {

class VideoDigestCapture {
 public:
  static std::string CheckPaths(const Options& options,
                                std::string_view source_url) {
    if (!options.video_digest_capture_path) {
      return {};
    }
    std::filesystem::path capture;
    try {
      capture = tools::ValidatePath(
          tools::ValidateName(*options.video_digest_capture_path), true);
    } catch (const std::runtime_error& error) {
      return std::string("invalid video digest capture path: ") + error.what();
    }
    const std::array<const std::optional<std::string>*, 2> others{
        &options.evidence_path, &options.pcm_capture_path};
    for (const std::optional<std::string>* other : others) {
      if (other->has_value() && SameFile(capture, **other)) {
        return "video digest capture, PCM capture and evidence must use "
               "different files";
      }
    }
    const auto source = penumbra::desktop::PathFromFileUrl(source_url);
    if ((source.ok() && SameFile(capture, *source)) ||
        (options.scenario_path && SameFile(capture, *options.scenario_path)) ||
        (options.ca_bundle_path &&
         SameFile(capture, *options.ca_bundle_path))) {
      return "video digest capture must use a different file from the inputs";
    }
    return {};
  }

  static std::optional<std::string> Digest(
      const penumbra::DecodedVideoFrame& frame) {
    const std::optional<penumbra::desktop::PlaneLayout> layout =
        penumbra::desktop::DescribePlanes(frame.format, frame.width,
                                          frame.height);
    if (!layout.has_value() ||
        !penumbra::desktop::HasUsablePlanes(frame, *layout)) {
      return std::nullopt;
    }
    std::vector<std::uint8_t> picture;
    for (std::size_t index = 0; index < layout->plane_count; ++index) {
      const penumbra::desktop::PlaneSpec& spec = layout->planes.at(index);
      const penumbra::VideoPlane& plane = frame.planes.at(index);
      const auto stride = static_cast<std::size_t>(plane.stride);
      const auto rows = static_cast<std::size_t>(spec.height);
      const std::span<const std::uint8_t> bytes(
          plane.data, (stride * (rows - 1)) + spec.RowBytes());
      for (std::size_t row = 0; row < rows; ++row) {
        const std::span<const std::uint8_t> line =
            bytes.subspan(row * stride, spec.RowBytes());
        picture.insert(picture.end(), line.begin(), line.end());
      }
    }
    penumbra::desktop::OpenSslCryptoProvider crypto;
    const penumbra::CryptoResult hash =
        crypto.ComputeHash(penumbra::HashAlgorithm::kSha256, picture);
    if (!hash.ok) {
      return std::nullopt;
    }
    constexpr std::string_view kHexDigits = "0123456789abcdef";
    std::string text;
    text.reserve(hash.bytes.size() * 2);
    for (const std::uint8_t byte : hash.bytes) {
      text.push_back(kHexDigits[static_cast<std::size_t>(byte >> 4U)]);
      text.push_back(kHexDigits[static_cast<std::size_t>(byte & 0x0FU)]);
    }
    return text;
  }

  bool Open(const std::optional<std::string>& capture_path) {
    if (!capture_path) {
      return true;
    }
    stream_.open(tools::ValidatePath(tools::ValidateName(*capture_path), true),
                 std::ios::trunc);
    if (!stream_) {
      std::cerr << "cannot open the video digest capture\n";
      return false;
    }
    return true;
  }

  [[nodiscard]] bool IsOpen() const { return stream_.is_open(); }

  void Attach(penumbra::desktop::DesktopPortOptions& desktop) {
    if (!IsOpen()) {
      return;
    }
    desktop.decoded_video_capture =
        [this](const penumbra::DecodedVideoFrame& frame) { Record(frame); };
  }

  void Record(const penumbra::DecodedVideoFrame& frame) {
    const std::optional<std::string> digest =
        frame.presentation_time.is_finite() ? Digest(frame) : std::nullopt;
    const std::scoped_lock lock(mutex_);
    if (!digest.has_value()) {
      unreadable_ = true;
      return;
    }
    stream_ << frame.presentation_time.InMicroseconds() << ' ' << frame.width
            << 'x' << frame.height << ' ' << *digest << '\n';
  }

  bool Finish() {
    if (!stream_.is_open()) {
      return true;
    }
    stream_.close();
    if (unreadable_) {
      std::cerr << "a decoded video frame had no time or no readable planes\n";
      return false;
    }
    if (!stream_) {
      std::cerr << "cannot write the video digest capture\n";
    }
    return stream_.good();
  }

 private:
  static bool SameFile(const std::filesystem::path& capture,
                       const std::filesystem::path& other) {
    std::error_code error;
    if (std::filesystem::equivalent(capture, other, error)) {
      return true;
    }
    const auto absolute_other = std::filesystem::absolute(other, error);
    return !error &&
           capture == std::filesystem::weakly_canonical(absolute_other, error);
  }

  std::ofstream stream_;
  std::mutex mutex_;
  bool unreadable_ = false;
};

}

#endif
