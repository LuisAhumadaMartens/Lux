#ifndef LUX_DESKTOP_UI_COMPOSE_H_
#define LUX_DESKTOP_UI_COMPOSE_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "lux/desktop_ui/ad_motion.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/error_details_layout.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/line_pointing.h"
#include "lux/desktop_ui/menu_motion.h"
#include "lux/desktop_ui/skip_feedback.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/theme_animator.h"
#include "penumbra/interface/port_types.h"
#include "umbra/player/text_track.h"
#include "umbra/text/caption_style.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

struct Interaction {
  std::optional<umbra::ui::ControlId> hover;
  std::optional<umbra::ui::ControlId> pressed;
  std::optional<std::size_t> menu_row;
  std::optional<Point> pointer;
  bool keyboard = false;
  bool pointer_focus_hidden = false;
  bool fill_focus = false;
};

struct ThemedChromeMotion {
  ChromeTransition track_height;
  ChromeTransition rail_opacity;
  ChromeTransition ending_track;
  ChromeTransition knob_scale;
  ChromeTransition shade_strength;
  ChromeTransition centre_play;
  ChromeTransition glass_presence;
  ChromeTransition glass_fullness;
  ChromeTransition ad_dots;
  ChromeTransition seek_preview;
  double seek_preview_fraction = 0;
  LineMotion seek_line;
  LineMotion volume_line;
  ChromeTransition ring;
  ChromeTransition centre_icon;
  ChromeTransition statistics_code{kStatisticsCodeGlide};
  std::optional<SpinnerLayout> last_ring;
  ChromeFade captions_pop;
  std::optional<bool> captions_on;

  [[nodiscard]] bool Active() const {
    return track_height.Active() || rail_opacity.Active() ||
           ending_track.Active() || knob_scale.Active() ||
           shade_strength.Active() || centre_play.Active() ||
           glass_presence.Active() || glass_fullness.Active() ||
           ad_dots.Active() || seek_line.Active() || seek_preview.Active() ||
           volume_line.Active() || ring.Active() || centre_icon.Active() ||
           !captions_pop.Settled();
  }
};

struct CaptionLayoutOptions {
  bool avoid_controls = true;
  int safe_area_percent = 100;
};

struct CaptionMotions;

struct FrameInput {
  const umbra::ui::ViewModel* view_model = nullptr;
  const Layout* layout = nullptr;
  const Style* style = nullptr;
  const TextShaper* shaper = nullptr;
  const StringCatalogue* catalogue = nullptr;
  std::int64_t now_us = 0;
  Interaction interaction;
  float chrome_alpha = 0;
  float slide_chrome_opacity = 1;
  bool touch_input = false;
  bool touch_seek_down = false;
  bool volume_touch = false;
  bool volume_held = false;
  bool glass_surfaces = false;
  bool high_contrast = false;
  Size viewport;
  Rect video_rect;
  float pixel_density = 1;
  const CaptionFonts* caption_fonts = nullptr;
  const SystemFallback* system_fallback = nullptr;
  std::span<const std::string> caption_languages;
  const std::vector<umbra::player::TextCue>* captions = nullptr;
  const std::vector<std::shared_ptr<const umbra::player::BitmapCue>>*
      caption_bitmaps = nullptr;
  std::int64_t media_time_us = 0;
  penumbra::CaptionPreferences caption_preferences;
  std::optional<umbra::text::CaptionAppearance> caption_appearance;
  CaptionLayoutOptions caption_layout;
  CaptionMotions* caption_motions = nullptr;
  std::optional<float> tv_caption_drop = std::nullopt;
  std::span<const std::string> caption_tracks;
  bool reduced_motion = false;
  const NoticeLayout* leaving_notice = nullptr;
  float notice_alpha = 1.0F;
  float notice_shift = 0;
  float notice_slide = 0;
  float error_alpha = 1.0F;
  float error_arrival = 1.0F;
  ErrorDetailsPose error_details_pose;
  std::int64_t statistics_readings_us = 0;
  float up_next_progress = 0;
  float ending_alpha = 1.0F;
  std::optional<float> volume_alpha;
  const ThemeAnimator* animator = nullptr;
  ThemedChromeMotion* chrome_motion = nullptr;
  AdBarPose ad_pose;
  MenuPose menu_pose;
  std::optional<SkipFrame> skip;
  const SkipShapes* skip_shapes = nullptr;
  const AdSoundShapes* ad_sound_shapes = nullptr;
};

[[nodiscard]] DrawList Compose(const FrameInput& input);

void PaintMenu(DrawList& list, const MenuLayout& menu, const Style& style,
               const Interaction& interaction, float alpha,
               const MenuPageMotion& motion = {}, bool glass = false);

[[nodiscard]] std::int64_t AdElapsed(const umbra::ui::AdPlayback& ad,
                                     std::int64_t now_us);
[[nodiscard]] std::int64_t ExtrapolatedPosition(
    const umbra::ui::SeekBarSection& seek_bar, std::int64_t now_us);
[[nodiscard]] double PlayheadFraction(const umbra::ui::SeekBarSection& seek_bar,
                                      std::int64_t position_us);

}

#endif
