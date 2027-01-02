#ifndef LUX_DESKTOP_UI_DESKTOP_UI_H_
#define LUX_DESKTOP_UI_DESKTOP_UI_H_

#include <SDL3/SDL_events.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_publisher.h"
#include "lux/desktop_ui/ad_motion.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/cursor_visibility.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/error_details_layout.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/input_translator.h"
#include "lux/desktop_ui/interface_fonts.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/system_fallback.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/theme_animator.h"
#include "lux/desktop_ui/up_next.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/desktop/video/window_presenter.h"
#include "penumbra/interface/system_fonts.h"
#include "umbra/player/text_track.h"
#include "umbra/text/caption_style.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/feed.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

struct DesktopUiOptions {
  std::shared_ptr<umbra::theme::ThemeFeed> theme;
  umbra::theme::Contexts contexts;
  Locale locale = Locale::kEnglish;
  std::function<void()> retry_playback;
  std::function<bool(const std::string&)> copy_text;
};

class DesktopUi {
 public:
  static absl::StatusOr<std::unique_ptr<DesktopUi>> Create(
      penumbra::desktop::WindowPresenter& presenter,
      umbra::ui::UiDriver& driver, const DesktopUiOptions& options);

  ~DesktopUi();
  DesktopUi(const DesktopUi&) = delete;
  DesktopUi& operator=(const DesktopUi&) = delete;

  bool HandleTouchWheel(const TouchWheel& wheel);
  bool HandleEvent(const SDL_Event& event,
                   std::span<const std::string> seek_devices = {},
                   bool seek_scroll_allowed = false,
                   bool volume_scroll_allowed = true);
  bool Frame(std::int64_t now_us);
  bool Frame() { return Frame(driver_.NowMicros()); }
  void SetSlideChromeOpacity(float opacity) { slide_chrome_opacity_ = opacity; }

  [[nodiscard]] const Layout& GetLayout() const { return layout_; }
  [[nodiscard]] const DrawList& GetDrawList() const { return draw_list_; }
  [[nodiscard]] const Style& CurrentStyle() const { return style_; }
  [[nodiscard]] const std::string& ThemeId() const { return theme_id_; }
  [[nodiscard]] const umbra::theme::Contexts& Contexts() const {
    return options_.contexts;
  }
  [[nodiscard]] umbra::theme::Palette ThemePalette() const { return palette_; }
  absl::Status SetTheme(std::shared_ptr<umbra::theme::ThemeFeed> theme,
                        const umbra::theme::Contexts& contexts);
  void SetReducedMotion(bool reduced);
  void SetGlassSurfaces(bool enabled) { glass_surfaces_ = enabled; }
  absl::Status SetInterfaceFont(std::vector<std::uint8_t> data);
  absl::Status SetSystemFont(std::vector<std::uint8_t> data);
  absl::Status SetSystemFontProvider(
      std::shared_ptr<const penumbra::SystemFontProvider> provider);
  void SetCaptionFonts(CaptionFontAttachments attachments);
  void SetCaptionCues(std::vector<umbra::player::TextCue> cues,
                      std::int64_t media_time_us,
                      std::vector<std::string> languages = {},
                      std::vector<std::string> tracks = {});
  void SetCaptionBitmaps(
      std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps);
  void SetCaptionPreferences(penumbra::CaptionPreferences preferences);
  void SetCaptionAppearance(
      std::optional<umbra::text::CaptionAppearance> appearance);
  void SetCaptionLayout(const CaptionLayoutOptions& options);
  void SetNextVideo(std::optional<NextVideoCard> next);
  [[nodiscard]] bool WantsStatistics() const;
  void SetStatistics(StatisticsReadings readings);
  void SetAccessibilityBridge(std::unique_ptr<AccessibilityBridge> bridge);
  bool HandleAccessibilityRequest(const AccessibilityRequest& request);

 private:
  struct PresentationGeometry {
    penumbra::desktop::PixelSize target;
    penumbra::desktop::PixelRect video;
    float density = 1.0F;

    friend bool operator==(const PresentationGeometry&,
                           const PresentationGeometry&) = default;
  };

  DesktopUi(penumbra::desktop::WindowPresenter& presenter,
            umbra::ui::UiDriver& driver, const DesktopUiOptions& options);

  [[nodiscard]] PresentationGeometry Geometry() const;
  void FollowTarget(const penumbra::desktop::OverlayTargetInfo& target);
  bool FollowGamut(penumbra::desktop::OverlayGamut gamut);
  bool ApplyInputDensity();
  void RevealVolume(bool volume_key, std::int64_t now_us);
  void DispatchPastHiddenVolume(umbra::ui::Input input);
  void ReportInputKind(const SDL_Event& event);
  void HandleErrorInput(const SDL_Event& event, const ErrorLayout& error);
  void HandleErrorBoundary(const SDL_Event& event);
  void RunErrorAction(ErrorAction action);
  void StepErrorFocus(std::span<const ErrorButton> buttons, bool reverse);
  void ExpireScroll();
  bool HandleStatisticsInput(const SDL_Event& event,
                             const StatisticsPanelLayout& panel);
  bool PressStatisticsPanel(const SDL_MouseButtonEvent& button,
                            const StatisticsPanelLayout& panel);
  void CopyStatistics();
  bool TakenByStatistics(const SDL_Event& event);
  bool TrackWindowFocus(const SDL_Event& event);
  void PreparePointerEvent(const SDL_Event& event, std::int64_t now_us,
                           bool volume_was_open);
  [[nodiscard]] bool SettingsFocused() const;
  [[nodiscard]] bool CopyText(const std::string& text) const;
  void ForgetClosedStatistics();
  void DispatchCloseStatistics();
  void RememberStatisticsCode();
  [[nodiscard]] bool StatisticsMoving() const;
  void AdvanceVolume(LayoutInput& layout_input);
  void UpdateLayout(Size viewport);
  bool AlignTouchSeek();
  bool ComposeFrame(const PresentationGeometry& geometry);
  void ReportAnimatedSlots();
  [[nodiscard]] float ChromeAlpha();
  void FrameNotice(FrameInput& input);
  void FrameError(FrameInput& input);
  void ReportAdVolume(const PresentationGeometry& geometry);
  float EndingEntrance(bool reduced_motion);
  void UpdateUpNextClock(std::int64_t now_us);
  [[nodiscard]] bool EndingMoving() const;
  absl::Status ApplyInterfaceFonts(
      std::shared_ptr<const std::vector<std::uint8_t>> inherited,
      std::shared_ptr<const std::vector<std::uint8_t>> system,
      const ThemeFontStack& stack);

  penumbra::desktop::WindowPresenter& presenter_;
  umbra::ui::UiDriver& driver_;
  DesktopUiOptions options_;
  std::string theme_id_;
  std::string icons_body_;
  std::string fonts_body_;
  ThemeFontStack theme_font_stack_{nullptr};
  Style style_;
  ThemeAnimator animator_;
  StringCatalogue catalogue_;
  std::shared_ptr<const std::vector<std::uint8_t>> inherited_font_;
  std::shared_ptr<const std::vector<std::uint8_t>> system_font_;
  std::shared_ptr<const penumbra::SystemFontProvider> system_font_provider_;
  std::shared_ptr<const SystemFallback> system_fallback_;
  std::vector<std::string> caption_languages_;
  std::shared_ptr<const FontFace> shared_face_;
  std::shared_ptr<TextShaper> shaper_;
  std::shared_ptr<UiOverlayBuilder> overlay_;
  CursorVisibility cursor_;
  InputTranslator translator_;
  std::int64_t scroll_time_us_ = 0;
  ChromeFade fade_;
  ChromeFade volume_fade_;
  ChromeFade volume_motion_;
  ChromeFade volume_thicken_;
  bool volume_shown_ = false;
  ChromeFade notice_fade_;
  float slide_chrome_opacity_ = 1;
  std::optional<std::int64_t> error_since_us_;
  bool error_arriving_ = false;
  ErrorDetailsMotion error_details_motion_;
  std::optional<NoticeLayout> shown_notice_;
  std::optional<NextVideoCard> next_video_;
  UpNextClock up_next_clock_;
  ChromeFade ending_fade_;
  ThemedChromeMotion chrome_motion_;
  AdBarMotion ad_motion_;
  MenuMotion menu_motion_;
  AdSoundShapes ad_sound_shapes_;
  SkipFeedbackMotion skip_motion_;
  SkipShapes skip_shapes_ = BuildSkipShapes();
  std::shared_ptr<const umbra::ui::ViewModel> snapshot_;
  Layout layout_;
  std::int64_t error_copied_until_ = 0;
  DrawList draw_list_;
  std::int64_t frame_time_us_ = 0;
  std::shared_ptr<CaptionFonts> caption_fonts_ =
      std::make_shared<CaptionFonts>(nullptr);
  std::vector<umbra::player::TextCue> caption_cues_;
  std::vector<std::shared_ptr<const umbra::player::BitmapCue>> caption_bitmaps_;
  std::int64_t caption_media_time_us_ = 0;
  penumbra::CaptionPreferences caption_preferences_;
  std::optional<umbra::text::CaptionAppearance> caption_appearance_;
  CaptionLayoutOptions caption_layout_;
  std::unique_ptr<CaptionMotions> caption_motions_;
  std::vector<std::string> caption_tracks_;
  std::unique_ptr<AccessibilityPublisher> accessibility_;
  umbra::theme::Palette palette_ = umbra::theme::Palette::kSrgb;
  SDL_MouseID error_press_device_ = 0;
  PresentationGeometry geometry_;
  std::uint16_t animated_slots_ = 0;
  std::uint16_t reduced_animation_slots_ = 0;
  std::uint16_t tv_animation_slots_ = 0;
  penumbra::desktop::OverlayGamut gamut_ =
      penumbra::desktop::OverlayGamut::kSrgb;
  bool glass_surfaces_ = false;
  bool window_focused_ = true;
  bool animating_ = false;
  std::optional<ErrorAction> error_focus_;
  bool error_focus_hidden_ = false;
  std::optional<ErrorAction> error_hover_;
  std::optional<ErrorAction> error_press_;
  bool error_touch_scroll_ = false;
  float error_details_scroll_ = 0;

  enum class StatisticsPress { kPanel, kClose, kCopy };

  std::optional<StatisticsReadings> statistics_readings_;
  std::int64_t statistics_readings_us_ = 0;
  std::optional<int> statistics_reading_;
  std::optional<int> statistics_last_code_;
  std::optional<StatisticsPress> statistics_press_;
  SDL_MouseID statistics_press_device_ = 0;
  std::optional<float> statistics_touch_y_;
  float statistics_scroll_ = 0;
  std::int64_t statistics_copied_until_ = 0;
};

}

#endif
