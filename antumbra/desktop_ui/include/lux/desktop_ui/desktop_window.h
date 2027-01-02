#ifndef LUX_DESKTOP_UI_DESKTOP_WINDOW_H_
#define LUX_DESKTOP_UI_DESKTOP_WINDOW_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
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

enum class PanelItemKind : std::uint8_t { kPage, kChoice, kToggle, kAction };
enum class PanelAnswerState : std::uint8_t { kNone, kCorrect, kWrong };

struct PanelItem {
  std::string id;
  std::string label;
  PanelItemKind kind = PanelItemKind::kChoice;
  bool selected = false;
  std::vector<PanelItem> children;
  std::string body{std::string_view{}};
  std::optional<std::uint8_t> percentage = std::nullopt;
  PanelAnswerState answer = PanelAnswerState::kNone;
  bool disabled = false;
};

struct DesktopWindowOptions {
  std::string title = "Lux";
  std::int32_t width = 1280;
  std::int32_t height = 720;
  bool fullscreen = false;
};

struct ThemeRegistration {
  std::span<const std::uint8_t> bundle;
  std::string_view expected_digest;
  bool allow_downgrade = false;
  bool allow_publisher_change = false;
};

enum class ThemeOperation : std::uint8_t { kSelection, kRegistration };

enum class ThemeSeverity : std::uint8_t { kWarning, kError };

struct ThemeDiagnostic {
  ThemeSeverity severity = ThemeSeverity::kError;
  std::string rule;
  std::string file;
  std::string member;
  std::string message;
};

struct ThemeReport {
  ThemeOperation operation = ThemeOperation::kSelection;
  bool registered = false;
  bool applied = false;
  std::string id;
  std::string version;
  std::vector<ThemeDiagnostic> diagnostics;
};

enum class CaptionStyleSeverity : std::uint8_t { kWarning, kError };

struct CaptionStyleDiagnostic {
  CaptionStyleSeverity severity = CaptionStyleSeverity::kError;
  std::string rule;
  std::string member;
  std::string message;
};

struct CaptionStyleReport {
  bool registered = false;
  std::string id;
  std::vector<CaptionStyleDiagnostic> diagnostics;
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

struct NextVideo {
  std::string title;
  std::string source;
  double duration_seconds = 0.0;
  std::vector<std::uint8_t> poster_rgba;
  std::uint32_t poster_width = 0;
  std::uint32_t poster_height = 0;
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
  [[nodiscard]] bool ShowPanel(const PanelItem& page);
  void SetNextVideo(std::optional<NextVideo> next);
  void SetPlayNextHandler(std::function<bool(const NextVideo&)> handler);
  void SetPanelChoiceHandler(
      std::function<void(std::string_view, std::string_view)> handler);
  [[nodiscard]] ThemeReport RegisterTheme(
      const ThemeRegistration& registration);
  [[nodiscard]] ThemeReport LatestThemeReport();
  [[nodiscard]] CaptionStyleReport RegisterCaptionStyle(std::string_view json);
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
