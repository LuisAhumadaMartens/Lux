#ifndef LUX_DESKTOP_UI_LAYOUT_H_
#define LUX_DESKTOP_UI_LAYOUT_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "umbra/player/text_track.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

struct TextBlock {
  std::string text;
  ShapedText shaped;
  Point origin;
  float font_size = 0;
};

enum class TrackGrowth { kFromCentre, kUpwards, kFromEdge };

struct PillFace {
  Rect box;
  bool solid = false;
};

struct ControlLayout {
  umbra::ui::ControlId id = umbra::ui::ControlId::kPlayPause;
  umbra::ui::ControlKind kind = umbra::ui::ControlKind::kButton;
  Rect hit;
  Rect icon;
  Rect track;
  Rect badge;
  IconId icon_id = IconId::kDot;
  bool slider = false;
  bool rtl = false;
  TrackGrowth growth = TrackGrowth::kFromCentre;
  bool vertical = false;
  float knob_diameter = 0;
  std::optional<TextBlock> label;
  std::optional<PillFace> pill;
  std::string_view region;
  std::optional<Rect> drawn = std::nullopt;
};

enum class ErrorAction : std::uint8_t {
  kRetry,
  kCopy,
  kLeaveFullscreen,
  kDetails,
  kBack
};

struct ErrorButton {
  ErrorAction action = ErrorAction::kCopy;
  Rect hit;
  std::optional<TextBlock> text;
  Rect icon = Rect{0, 0, 0, 0};
};

enum class CardStyle { kPanel, kSheet, kDrawer, kList };

struct ErrorDetailsLayout {
  bool open = false;
  bool rows_enter_from_right = false;
  float scroll = 0;
  float scroll_limit = 0;
  std::optional<Rect> scroll_area;
  Rect box;
  std::optional<Rect> rule = std::nullopt;
  std::optional<TextBlock> heading = std::nullopt;
  std::vector<TextBlock> labels;
  std::vector<TextBlock> values;
  std::vector<std::string> rows;
};

struct ErrorLayout {
  CardStyle style = CardStyle::kPanel;
  Rect surface;
  float surface_radius = 0;
  bool plain_retry = false;
  bool rtl = false;
  Rect panel;
  Rect icon;
  std::vector<TextBlock> title;
  std::vector<TextBlock> message;
  std::string heading;
  std::string advice;
  std::string code;
  std::string copy_text;
  std::optional<ErrorDetailsLayout> details;
  std::vector<ErrorButton> buttons;
  bool compact = false;
  std::optional<ErrorAction> focus;
  std::optional<ErrorAction> hover;
};

struct NoticeLayout {
  CardStyle style = CardStyle::kPanel;
  bool full = false;
  Rect surface;
  Rect card;
  Rect icon;
  std::vector<TextBlock> lines;
  Rect close;
  Rect close_hit;
  std::string message;
  float radius = 0;
  std::optional<TextBlock> code;
};

struct ReconnectLayout {
  std::vector<TextBlock> text;
  std::vector<TextBlock> detail;
  Rect bounds;
  Rect surface;
  std::optional<CardStyle> style;
  std::string message;
};

struct NextVideoCard {
  std::string title;
  std::int64_t duration_us = 0;
  std::shared_ptr<const umbra::player::BitmapCue> poster;
  std::shared_ptr<const umbra::player::BitmapCue> drawer_poster;
};

struct UpNextLayout {
  Rect card;
  Rect art;
  std::optional<TextBlock> label;
  TextBlock title;
  std::optional<TextBlock> duration;
  std::shared_ptr<const umbra::player::BitmapCue> poster;
  std::string heading;
  CardStyle style = CardStyle::kPanel;
  bool panel = true;
  bool centred = false;
  bool full_height = false;
  bool text_buttons = false;
  bool rtl = false;
  float radius = 0;
  float ring = 0;
  float ring_icon = 0;
};

struct LiveEndedLayout {
  Rect box;
  std::vector<TextBlock> lines;
  std::string message;
};

struct SpinnerLayout {
  Point centre;
  float radius = 0;
  float dot = 0;
  float side = 0;
  bool themed = false;
  bool ring = false;
  float ring_height = 0;
  float ring_gap = 0;
  float disc = 0;
};

struct MenuGlyph {
  Rect box;
  IconId icon = IconId::kChevron;
};

struct MenuTagLayout {
  Rect box;
  TextBlock text;
};

enum class MenuRowShape : std::uint8_t {
  kRow,
  kChip,
  kSegment,
  kPill,
  kOpener,
  kBar
};

struct MenuRowLayout {
  std::shared_ptr<const umbra::ui::MenuNode> target;
  Rect hit;
  std::optional<Rect> press;
  TextBlock label;
  std::optional<TextBlock> value;
  std::optional<MenuTagLayout> tag;
  std::optional<TextBlock> marker;
  std::optional<Rect> check;
  std::optional<MenuGlyph> leading;
  std::optional<MenuGlyph> trailing;
  std::optional<Rect> divider;
  std::int32_t item = -1;
  std::int32_t section = -1;
  MenuRowShape shape = MenuRowShape::kRow;
  bool command = false;
  bool action = false;
  bool disabled = false;
  bool header = false;
  bool category = false;
  bool selected = false;
  bool highlighted = false;
  std::optional<Rect> well = std::nullopt;
  std::optional<TextBlock> caption = std::nullopt;
  std::optional<Rect> bar = std::nullopt;
  bool playing = false;
  std::string name;
};

struct MenuCloseLayout {
  Rect hit;
  TextBlock glyph;
  std::optional<Rect> icon;
};

enum class MenuLookKind : std::uint8_t { kPanel, kList, kSheet, kDrawer };

struct MenuPlate {
  Rect box;
  float radius = 0;
  float alpha = 0;
};

struct MenuText {
  TextBlock text;
  float alpha = 1;
  bool emphasis = false;
};

struct MenuPanelLook {
  MenuLookKind kind = MenuLookKind::kPanel;
  float scale = 1;
  float corner = 0;
  float opacity = 0;
  float list_top = 0;
  float captions_aside = 0;
  bool television = false;
};

struct MenuLayout {
  std::shared_ptr<const umbra::ui::MenuNode> page;
  Rect panel;
  std::vector<MenuRowLayout> rows;
  std::vector<MenuPlate> plates;
  std::vector<MenuText> texts;
  bool full_player = false;
  bool more_below = false;
  std::optional<TextBlock> title;
  std::optional<MenuCloseLayout> close;
  std::optional<MenuPanelLook> look;

  [[nodiscard]] std::optional<std::size_t> HitRow(Point point) const;
};

struct SurfaceArea {
  Rect area;
  std::string surface;
  std::string_view region;
  float radius = 0;

  friend bool operator==(const SurfaceArea&, const SurfaceArea&) = default;
};

struct CentrePlayLayout {
  Rect box;
  Rect icon;
  IconId icon_id = IconId::kPlay;
  umbra::ui::CentrePlay kind = umbra::ui::CentrePlay::kBare;
  bool shown = false;
  bool pressable = false;
  bool loading = false;

  friend bool operator==(const CentrePlayLayout&,
                         const CentrePlayLayout&) = default;
};

struct BarSpacing {
  float box = 0;
  float gap = 0;
  float button_gap = 0;
  float row_gap = 0;
  float side = 0;
  float bottom = 0;
  float glass_top = 0;
  float glass_side = 0;
  float glass_bottom = 0;
  float glass_radius = 0;
  float edge_inset = 0;
  float reach = 0;
  float button_above = 0;
  float button_across = 0;
  float button_below = 0;
  float row_reach = 0;
  float seek_reach = 0;
  float scale = 1;
  std::optional<float> text;

  friend bool operator==(const BarSpacing&, const BarSpacing&) = default;
};

struct BarConditions {
  Size viewport;
  float target = 0;
  bool touch = false;
  bool tv = false;
  bool fullscreen = false;
  bool edge = false;
  umbra::ui::ControlGlass glass = umbra::ui::ControlGlass::kFull;
};

[[nodiscard]] BarSpacing BarSpacingFor(const umbra::ui::ControlSpacing& spacing,
                                       const BarConditions& conditions);

enum class LiveKind { kNone, kFixed, kRewind };

struct CaptionConditions {
  Size viewport;
  std::size_t rows = 0;
  bool touch = false;
  bool tv = false;
  bool edge = false;
  bool glass = false;
  LiveKind live = LiveKind::kNone;
};

struct CaptionPlacement {
  float shown = 0;
  float hidden = 0;
  float card = 0;
  std::optional<float> text;

  friend bool operator==(const CaptionPlacement&,
                         const CaptionPlacement&) = default;
};

[[nodiscard]] CaptionPlacement CaptionPlacementFor(
    std::int64_t captions_px, const CaptionConditions& conditions);

enum class TimeSide { kPrimary, kSecondary };

struct AdTrackLayout {
  Rect track;
  Rect clock;
  float font_size = 0;
  float baseline = 0;
  bool rtl = false;
  bool square = false;
};

struct AdSpeaker {
  Rect icon;
  IconId icon_id = IconId::kVolumeOn;
};

struct AdLabels {
  std::string full;
  std::string brief;
  bool shortened = false;
};

struct AdBarLayout {
  Rect backdrop;
  std::optional<Rect> panel;
  float panel_radius = 0;
  std::optional<Rect> badge;
  float badge_radius = 0;
  std::string countdown;
  std::optional<AdSpeaker> speaker;
  std::optional<AdLabels> labels;
  float speaker_room = 0;
  int steps = 0;
  bool gave_way = false;
};

struct LayoutInput;

[[nodiscard]] CardStyle CardStyleOf(std::string_view style);

[[nodiscard]] bool ThemedUpright(const LayoutInput& input);

struct Layout {
  Size viewport;
  umbra::ui::ViewportControls viewport_controls =
      umbra::ui::ViewportControls::kWide;
  bool inset_touch_menu = false;
  Rect band;
  Rect provider_reserved;
  std::vector<SurfaceArea> surfaces;
  std::vector<Rect> areas;
  std::vector<ControlLayout> controls;
  std::optional<Rect> time_box;
  std::optional<Rect> secondary_time_box;
  std::optional<Rect> time_touch;
  std::optional<Rect> secondary_time_touch;
  std::string_view time_region;
  std::string_view secondary_time_region;
  bool combined_time = true;
  bool volume_available = false;
  bool volume_right_group = false;
  bool elapsed_time_only = false;
  bool statistics_holding = false;
  bool seek_hidden = false;
  bool compact_ending = false;
  std::optional<ControlLayout> fading_seek;
  std::optional<Rect> minimal_track;
  bool resting_seek_visible = false;
  bool clock_cycle = false;
  std::optional<TextBlock> ad_position;
  std::optional<TextBlock> ad_countdown;
  std::optional<AdTrackLayout> ad_track;
  std::optional<AdBarLayout> ad_bar;
  std::optional<TextBlock> live_clock_separator;
  float time_baseline = 0;
  float secondary_time_baseline = 0;
  float time_font_size = 0;
  std::string time_separator = " / ";
  float time_separator_margin = 0;
  std::optional<ErrorLayout> error;
  std::optional<NoticeLayout> notice;
  std::optional<ReconnectLayout> reconnecting;
  std::optional<LiveEndedLayout> live_ended;
  std::optional<StatisticsCodeLayout> statistics_code;
  std::optional<StatisticsPanelLayout> statistics_panel;
  std::optional<UpNextLayout> up_next;
  std::optional<SpinnerLayout> spinner;
  std::optional<MenuLayout> menu;
  std::optional<CentrePlayLayout> centre_play;
  bool touch_picture_play_pause = false;
  std::optional<CaptionPlacement> captions;
  std::optional<Rect> volume_hover;
  std::optional<Rect> volume_body;
  std::optional<ControlLayout> closed_volume;

  [[nodiscard]] const ControlLayout* Find(umbra::ui::ControlId id) const;
  [[nodiscard]] std::optional<umbra::ui::ControlId> HitTest(Point point) const;
  [[nodiscard]] bool OnUpNext(Point point) const;
  [[nodiscard]] std::optional<umbra::ui::ControlId> HitUpNext(
      Point point) const;
  [[nodiscard]] bool MenuCoversChrome() const;
  [[nodiscard]] std::optional<TimeSide> HitClock(Point point) const;
  [[nodiscard]] std::optional<TimeSide> TouchClockAt(Point point) const;
  [[nodiscard]] bool InBand(Point point) const;
  [[nodiscard]] bool IntersectsProviderReserved(const Rect& view) const;
};

struct LayoutInput {
  Size viewport;
  const umbra::ui::ViewModel* view_model = nullptr;
  const Style* style = nullptr;
  const TextShaper* shaper = nullptr;
  const StringCatalogue* catalogue = nullptr;
  bool error_code_copied = false;
  float error_details_scroll = 0;
  bool volume_open = false;
  bool volume_touch = false;
  std::optional<float> volume_openness = std::nullopt;
  bool volume_pointed = false;
  std::optional<float> volume_thickening = std::nullopt;
  const StatisticsReadings* statistics_readings = nullptr;
  std::optional<int> statistics_seconds_back = std::nullopt;
  std::optional<int> statistics_last_code = std::nullopt;
  float statistics_scroll = 0;
  bool statistics_copied = false;
  bool ad_speaker = false;
  std::optional<int> ad_steps = std::nullopt;
  const NextVideoCard* next_video = nullptr;
};

[[nodiscard]] std::optional<float> TouchMenuInset(const LayoutInput& input);
[[nodiscard]] Layout ComputeLayout(const LayoutInput& input);
[[nodiscard]] umbra::ui::ViewportControls ViewportControlsFor(Size viewport,
                                                              bool spaced);

[[nodiscard]] std::optional<MenuLayout> PlaceMenu(const LayoutInput& input,
                                                  const Layout& layout);

[[nodiscard]] std::string TimeText(const umbra::ui::SeekBarSection& seek_bar,
                                   umbra::ui::TimeMode mode, TimeSide side,
                                   bool combined, std::int64_t position_us,
                                   const StringCatalogue& catalogue,
                                   bool reserve, bool elapsed_only = false,
                                   std::string_view separator = " / ");

[[nodiscard]] double SliderFraction(const ControlLayout& control, float x);
[[nodiscard]] double SliderFraction(const ControlLayout& control, Point point);
[[nodiscard]] std::string ClockText(const umbra::ui::SeekBarSection& seek_bar,
                                    std::int64_t position_us,
                                    const StringCatalogue& catalogue,
                                    bool reserve);

}

#endif
