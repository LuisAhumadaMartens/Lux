#ifndef LUX_DESKTOP_UI_DESKTOP_WINDOW_H_
#define LUX_DESKTOP_UI_DESKTOP_WINDOW_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "umbra/player/player.h"

namespace umbra::base {
class TickClock;
}

namespace lux::desktop_ui {

namespace internal {
class DesktopWindowAccess;
}

struct DesktopWindowOptions {
  std::string title = "Lux";
  std::int32_t width = 1280;
  std::int32_t height = 720;
  bool fullscreen = false;
};

struct VideoEffectParameter {
  std::string name;
  float value = 0.0F;
};

struct VideoEffect {
  std::string name;
  std::vector<VideoEffectParameter> parameters;
  bool blur = false;
  std::uint32_t passes = 1;
  std::span<const std::uint8_t> spirv;
  std::span<const std::uint8_t> msl;
};

enum class VideoEffectStatus : std::uint8_t {
  kRegistered,
  kInvalidName,
  kInvalidParameters,
  kUnsupportedPasses,
  kMissingShader,
};

class DesktopWindow {
 public:
  [[nodiscard]] static std::unique_ptr<DesktopWindow> Create(
      umbra::player::Player& player, const DesktopWindowOptions& options = {});

  DesktopWindow(const DesktopWindow&) = delete;
  DesktopWindow& operator=(const DesktopWindow&) = delete;
  ~DesktopWindow();

  [[nodiscard]] bool PumpEvents();
  [[nodiscard]] bool RenderFrame();
  [[nodiscard]] bool PlayVast(
      std::string_view response,
      std::function<void(std::string_view)> on_error = {});
  void ResumeAd();
  [[nodiscard]] VideoEffectStatus RegisterVideoEffect(
      const VideoEffect& effect);

 private:
  friend class internal::DesktopWindowAccess;
  class Impl;
  [[nodiscard]] static std::unique_ptr<DesktopWindow> CreateWithClock(
      umbra::player::Player& player, const DesktopWindowOptions& options,
      const umbra::base::TickClock& clock);
  explicit DesktopWindow(std::shared_ptr<Impl> impl);
  std::shared_ptr<Impl> impl_;
};

}

#endif
