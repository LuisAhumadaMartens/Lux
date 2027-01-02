#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "umbra/theme/layout.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

constexpr double kLowVolume = 0.5;

struct Spec {
  ControlId id;
  std::string_view name;
  ControlKind kind;
  Slot slot;
};

constexpr std::array<Spec, 15> kBuiltIn{{
    {.id = ControlId::kReplayCentre,
     .name = "replay_centre",
     .kind = ControlKind::kButton,
     .slot = Slot::kLeading},
    {.id = ControlId::kUpNextPlay,
     .name = "up_next_play",
     .kind = ControlKind::kButton,
     .slot = Slot::kLeading},
    {.id = ControlId::kUpNextCancel,
     .name = "up_next_cancel",
     .kind = ControlKind::kButton,
     .slot = Slot::kLeading},
    {.id = ControlId::kSeekBar,
     .name = "seek_bar",
     .kind = ControlKind::kSlider,
     .slot = Slot::kProgress},
    {.id = ControlId::kPlayPause,
     .name = "play_pause",
     .kind = ControlKind::kButton,
     .slot = Slot::kLeading},
    {.id = ControlId::kMute,
     .name = "mute",
     .kind = ControlKind::kToggleButton,
     .slot = Slot::kLeading},
    {.id = ControlId::kVolume,
     .name = "volume",
     .kind = ControlKind::kSlider,
     .slot = Slot::kLeading},
    {.id = ControlId::kLive,
     .name = "live",
     .kind = ControlKind::kButton,
     .slot = Slot::kLeading},
    {.id = ControlId::kAdLearnMore,
     .name = "ad_learn_more",
     .kind = ControlKind::kButton,
     .slot = Slot::kLeading},
    {.id = ControlId::kHdr,
     .name = "hdr",
     .kind = ControlKind::kToggleButton,
     .slot = Slot::kTrailing},
    {.id = ControlId::kCaptions,
     .name = "captions",
     .kind = ControlKind::kToggleButton,
     .slot = Slot::kTrailing},
    {.id = ControlId::kSettings,
     .name = "settings",
     .kind = ControlKind::kMenuButton,
     .slot = Slot::kTrailing},
    {.id = ControlId::kPictureInPicture,
     .name = "pip",
     .kind = ControlKind::kToggleButton,
     .slot = Slot::kTrailing},
    {.id = ControlId::kFullscreen,
     .name = "fullscreen",
     .kind = ControlKind::kToggleButton,
     .slot = Slot::kTrailing},
    {.id = ControlId::kSkipAd,
     .name = "skip_ad",
     .kind = ControlKind::kButton,
     .slot = Slot::kTrailing},
}};

std::int64_t Seconds(Micros micros) { return micros / 1'000'000; }

TextArg IntArg(std::string name, std::int64_t value) {
  return TextArg{.name = std::move(name), .value = value};
}

Micros SeekSample(const UiState& state) {
  const Media& media = state.media;
  const auto* scrubbing = std::get_if<scrub::Scrubbing>(&state.scrub);
  if (scrubbing == nullptr) {
    return ClampToWindow(media, media.value_position_us);
  }
  const auto length =
      static_cast<double>(media.window_end_us - media.window_start_us);
  return media.window_start_us +
         static_cast<Micros>(std::llround(scrubbing->fraction * length));
}

void FillSeekBar(const UiState& state, ControlView& view) {
  const Media& media = state.media;
  const Micros sample = SeekSample(state);
  const Micros length = media.window_end_us - media.window_start_us;
  view.label_key = "control.seek";
  view.icon_token = "icon.seek";
  view.visible = !InAdBreak(state) && (!media.live || HasLiveDvr(media)) &&
                 (!LiveEnded(state) || ReplayAvailable(state));
  view.enabled = CanSeek(state);
  view.value_min = 0;
  view.value_max = 1;
  view.value_now = length > 0
                       ? static_cast<double>(sample - media.window_start_us) /
                             static_cast<double>(length)
                       : 0;
  if (media.live) {
    view.value_text = ValueText{
        .key = "value.live",
        .args = {IntArg("behind_s", Seconds(media.window_end_us - sample))}};
  } else if (media.duration_known) {
    view.value_text =
        ValueText{.key = "value.time_of_total",
                  .args = {IntArg("elapsed_s", Seconds(sample)),
                           IntArg("total_s", Seconds(media.duration_us))}};
  }
}

bool AdVolumeFits(const UiState& state, const UiConfig& config) {
  return state.ad_volume_fits || !config.control_spacing.has_value();
}

void FillMute(const Media& media, ControlView& view) {
  const bool silent = media.muted || media.volume <= 0;
  view.visible = true;
  view.enabled = true;
  view.pressed = silent;
  view.label_key = "control.mute";
  if (silent) {
    view.icon_token = "icon.volume_off";
  } else {
    view.icon_token =
        media.volume < kLowVolume ? "icon.volume_low" : "icon.volume_on";
  }
}

void FillVolume(const UiState& state, ControlView& view) {
  const Media& media = state.media;
  view.label_key = "control.volume";
  view.icon_token = "icon.volume";
  view.visible = true;
  view.enabled = true;
  view.value_min = 0;
  view.value_max = 1;
  view.value_now = media.muted ? 0 : media.volume;
  if (media.muted) {
    view.value_text = ValueText{.key = "value.muted", .args = {}};
  } else {
    view.value_text = ValueText{
        .key = "value.percent",
        .args = {IntArg("percent", std::llround(media.volume * 100))}};
  }
}

void FillPictureInPicture(const UiState& state, const UiConfig& config,
                          ControlView& view) {
  view.visible = config.pip_enabled && state.pip_available && !InAdBreak(state);
  view.enabled = view.visible && PlaybackAvailable(state);
  view.pressed = InPip(state);
  view.label_key = "control.pip";
  view.icon_token = "icon.pip";
}

void FillCaptions(const UiState& state, const UiConfig& config,
                  ControlView& view) {
  view.visible = state.captions_available && !InAdBreak(state) &&
                 AllowsViewportControl(config.viewport_controls, view.id);
  view.enabled = view.visible && PlaybackAvailable(state);
  view.pressed = state.captions;
  view.label_key = "control.subtitles";
  view.icon_token = state.captions ? "icon.captions_on" : "icon.captions";
}

const MenuNode* FindMenuNode(const MenuNode* root, std::string_view id) {
  if (root == nullptr) {
    return nullptr;
  }
  if (root->id == id) {
    return root;
  }
  for (const MenuNode& child : root->children) {
    if (const MenuNode* found = FindMenuNode(&child, id)) {
      return found;
    }
  }
  return nullptr;
}

void FillHdr(const UiState& state, const UiConfig& config, ControlView& view) {
  if (!AllowsViewportControl(config.viewport_controls, view.id) ||
      (config.viewport_controls == ViewportControls::kUpright &&
       (state.media.live || (config.theme_layout != nullptr &&
                             config.theme_layout->name == "inline")))) {
    return;
  }
  const MenuNode* hdr = FindMenuNode(state.menu_root.get(), "picture:hdr");
  const MenuNode* sdr = FindMenuNode(state.menu_root.get(), "picture:sdr");
  const MenuNode* current = FindMenuNode(state.menu_root.get(), "picture:auto");
  view.visible = config.detailed_menu && hdr != nullptr && sdr != nullptr;
  view.enabled = view.visible && PlaybackAvailable(state);
  view.pressed = current != nullptr && current->video.has_value() &&
                 current->video->range != QualityRange::kSdr;
  view.label_key = "control.hdr";
}

bool Wanted(const UiConfig& config, ControlId id) {
  return (id != ControlId::kCaptions ||
          (config.captions_button && config.theme_layout != nullptr)) &&
         (id != ControlId::kHdr || config.detailed_menu);
}

bool IsUpNext(ControlId id) {
  return id == ControlId::kUpNextPlay || id == ControlId::kUpNextCancel;
}

void FillPlayPause(const UiState& state, ControlView& view) {
  const bool in_ad = InAdBreak(state);
  const bool paused = PlaybackControlPaused(state);
  view.visible = in_ad || !LiveEnded(state) || ReplayAvailable(state);
  view.enabled = view.visible && (in_ad || PlaybackAvailable(state));
  view.label_key = paused ? "control.play" : "control.pause";
  view.icon_token = paused ? "icon.play" : "icon.pause";
  if (ReplayAvailable(state)) {
    view.label_key = "control.replay";
    view.icon_token = "icon.replay";
  }
}

void FillUpNext(const UiState& state, ControlView& view) {
  const bool cancel = view.id == ControlId::kUpNextCancel;
  view.visible = !cancel || state.up_next.remaining_seconds > 0;
  view.enabled = view.visible;
  view.label_key = cancel ? "control.cancel" : "control.play_now";
  view.icon_token = "icon.play";
}

void LeaveVolumeToTheTelevision(const UiConfig& config, ControlView& view) {
  const bool volume =
      view.id == ControlId::kMute || view.id == ControlId::kVolume;
  if (volume && config.theme_layout != nullptr &&
      config.layout == Layout::kTv) {
    view.visible = false;
  }
}

void FillBuiltIn(const UiState& state, const UiConfig& config,
                 ControlView& view) {
  const Media& media = state.media;
  const bool in_ad = InAdBreak(state);
  switch (view.id) {
    case ControlId::kPlayPause:
      FillPlayPause(state, view);
      break;
    case ControlId::kReplayCentre:
      view.visible = state.replay_centre_placed;
      view.enabled = state.replay_centre_placed;
      view.label_key = "control.replay";
      view.icon_token = "icon.replay";
      break;
    case ControlId::kUpNextPlay:
    case ControlId::kUpNextCancel:
      FillUpNext(state, view);
      break;
    case ControlId::kSeekBar:
      FillSeekBar(state, view);
      break;
    case ControlId::kMute:
      FillMute(media, view);
      view.leads_ads = in_ad && !AdVolumeFits(state, config);
      if (view.leads_ads) {
        view.visible = view.pressed == true && config.layout != Layout::kTv;
        view.label_key = "control.unmute";
        view.pressed.reset();
      }
      break;
    case ControlId::kVolume:
      FillVolume(state, view);
      view.visible =
          !in_ad || (AdVolumeFits(state, config) &&
                     AllowsViewportControl(config.viewport_controls, view.id));
      break;
    case ControlId::kLive:
      view.visible = media.live && !in_ad && !LiveEnded(state);
      view.enabled = view.visible && PlaybackAvailable(state);
      view.label_key = media.at_live_edge ? "control.live" : "control.go_live";
      view.icon_token = "icon.dot";
      break;
    case ControlId::kSettings: {
      const bool has_items =
          state.menu_root != nullptr && !state.menu_root->children.empty();
      view.visible = !in_ad && has_items;
      view.enabled = true;
      const auto* open = std::get_if<menu::Open>(&state.menu);
      view.expanded = open != nullptr && !open->plugin_root;
      view.label_key = "control.settings";
      view.icon_token = "icon.settings";
      break;
    }
    case ControlId::kFullscreen: {
      const bool fullscreen = Is<presentation::Fullscreen>(state.presentation);
      view.visible = state.fullscreen_available || fullscreen;
      view.enabled = view.visible;
      view.pressed = fullscreen;
      view.label_key = "control.fullscreen";
      view.icon_token =
          fullscreen ? "icon.fullscreen_exit" : "icon.fullscreen_enter";
      break;
    }
    case ControlId::kPictureInPicture:
      FillPictureInPicture(state, config, view);
      break;
    case ControlId::kCaptions:
      FillCaptions(state, config, view);
      break;
    case ControlId::kHdr:
      FillHdr(state, config, view);
      break;
    case ControlId::kSkipAd: {
      const auto* adbreak = std::get_if<ad::Break>(&state.ad);
      view.visible = adbreak != nullptr && !adbreak->provider_owns_skip &&
                     adbreak->skip != AdSkip::kNotSkippable;
      view.enabled = view.visible && adbreak != nullptr &&
                     adbreak->skip == AdSkip::kAvailable;
      view.label_key = "control.skip_ad";
      view.icon_token = "icon.skip_ad";
      break;
    }
    case ControlId::kAdLearnMore: {
      const auto* adbreak = std::get_if<ad::Break>(&state.ad);
      view.visible = adbreak != nullptr && adbreak->click_through &&
                     adbreak->owner == AdInputOwner::kUi &&
                     config.viewport_controls != ViewportControls::kMinimal;
      view.enabled = view.visible;
      view.label_key = "control.ad_learn_more";
      view.icon_token = "icon.open_external";
      break;
    }
    case ControlId::kFirstCustom:
      break;
  }
  const bool way_out =
      (view.id == ControlId::kFullscreen &&
       Is<presentation::Fullscreen>(state.presentation)) ||
      (view.id == ControlId::kPictureInPicture && InPip(state));
  if (LiveOver(state) && !way_out) {
    view.visible = false;
    view.enabled = false;
  }
}

ControlView BuiltInView(const UiState& state, const UiConfig& config,
                        const Spec& spec) {
  ControlView view;
  view.id = spec.id;
  view.name = std::string(spec.name);
  view.kind = spec.kind;
  view.role = spec.kind == ControlKind::kSlider ? Role::kSlider : Role::kButton;
  view.slot = spec.slot;
  FillBuiltIn(state, config, view);
  LeaveVolumeToTheTelevision(config, view);
  return view;
}

ControlView CustomView(const UiState& state, const CustomControl& custom) {
  ControlView view;
  view.id = custom.id;
  view.name = custom.name;
  view.kind = ControlKind::kCustom;
  view.role = Role::kButton;
  view.slot = custom.slot;
  view.visible = custom.visible && !InAdBreak(state);
  view.enabled = custom.enabled;
  view.pressed = custom.pressed;
  view.label_key = custom.label_key;
  view.icon_token = custom.icon_token;
  return view;
}

bool Contains(const std::vector<std::string>& names, std::string_view name) {
  return std::ranges::find(names, name) != names.end();
}

void OrderByLayout(const theme::ThemeLayout& layout,
                   const std::vector<std::string>& control_order,
                   bool ads_beside_play, bool volume_beside_play,
                   std::vector<ControlView>& views) {
  const LayoutSection section = PlaceLayout(
      layout, views, control_order, ads_beside_play, volume_beside_play);
  std::vector<ControlId> order;
  for (const LayoutRegionView& region : section.regions) {
    for (const LayoutRowView& row : region.rows) {
      for (const LayoutItemView& item : row.items) {
        order.insert(order.end(), item.controls.begin(), item.controls.end());
      }
    }
  }
  order.insert(order.end(), section.ad_band.begin(), section.ad_band.end());
  const auto rank = [&order](ControlId id) {
    return std::ranges::find(order, id) - order.begin();
  };
  std::ranges::stable_sort(
      views, [&rank](const ControlView& lhs, const ControlView& rhs) {
        return rank(lhs.id) < rank(rhs.id);
      });
}

bool Offered(const UiState& state, ControlId id) {
  if (id == ControlId::kHdr) {
    return !InAdBreak(state);
  }
  if (id == ControlId::kReplayCentre) {
    return ReplayAvailable(state);
  }
  return !IsUpNext(id) || UpNextShown(state);
}

bool ViewportFocusable(const UiConfig& config, ControlId id,
                       bool minimal_replay) {
  if (IsUpNext(id)) {
    return true;
  }
  if (minimal_replay &&
      (id == ControlId::kReplayCentre || id == ControlId::kPlayPause)) {
    return id == ControlId::kReplayCentre;
  }
  return AllowsViewportControl(config.viewport_controls, id);
}

void AppendSideways(const std::vector<ControlId>& row, bool control_bar_rtl,
                    std::optional<ControlId> above,
                    std::optional<ControlId> below,
                    std::vector<FocusEdges>& edges) {
  for (std::size_t i = 0; i < row.size(); ++i) {
    FocusEdges edge;
    edge.id = row[i];
    if (i > 0) {
      edge.left = row[i - 1];
    }
    if (i + 1 < row.size()) {
      edge.right = row[i + 1];
    }
    if (control_bar_rtl) {
      std::swap(edge.left, edge.right);
    }
    if (row[i] != ControlId::kVolume) {
      edge.up = above;
    }
    edge.down = below;
    edges.push_back(edge);
  }
}

}

std::size_t ControlOrderIndex(const std::vector<std::string>& control_order,
                              std::string_view name) {
  const auto found = std::ranges::find(control_order, name);
  return static_cast<std::size_t>(found - control_order.begin());
}

const ControlView* FindControl(const std::vector<ControlView>& controls,
                               ControlId id) {
  const auto found = std::ranges::find_if(
      controls, [id](const ControlView& view) { return view.id == id; });
  return found == controls.end() ? nullptr : &*found;
}

bool IsBuiltInControlName(std::string_view name) {
  return std::ranges::any_of(
      kBuiltIn, [name](const Spec& spec) { return spec.name == name; });
}

std::vector<ControlView> DeriveControls(const UiState& state,
                                        const UiConfig& config) {
  std::vector<ControlView> views;
  for (const Spec& spec : kBuiltIn) {
    if (Offered(state, spec.id) && Wanted(config, spec.id) &&
        !Contains(config.hidden_controls, spec.name)) {
      views.push_back(BuiltInView(state, config, spec));
    }
  }
  for (const CustomControl& custom : state.custom) {
    if (!Contains(config.hidden_controls, custom.name)) {
      views.push_back(CustomView(state, custom));
    }
  }
  std::ranges::stable_sort(
      views, [&config](const ControlView& lhs, const ControlView& rhs) {
        if (lhs.slot != rhs.slot) {
          return lhs.slot < rhs.slot;
        }
        return ControlOrderIndex(config.control_order, lhs.name) <
               ControlOrderIndex(config.control_order, rhs.name);
      });
  if (config.theme_layout != nullptr) {
    OrderByLayout(*config.theme_layout, config.control_order,
                  config.control_spacing.has_value(), config.volume_beside_play,
                  views);
  }
  const bool chrome_visible = ChromeVisible(state);
  const ControlView* replay = FindControl(views, ControlId::kReplayCentre);
  const bool minimal_replay =
      config.viewport_controls == ViewportControls::kMinimal &&
      replay != nullptr && replay->enabled;
  for (ControlView& view : views) {
    view.visible = view.visible &&
                   (chrome_visible || (IsUpNext(view.id) && !InPip(state)));
    const bool viewport_focusable =
        ViewportFocusable(config, view.id, minimal_replay);
    view.focusable = view.visible && view.enabled &&
                     (InAdBreak(state) || viewport_focusable);
  }
  return views;
}

std::vector<FocusEdges> BuildFocusEdges(
    const std::vector<ControlView>& controls, bool control_bar_rtl) {
  std::vector<ControlId> row;
  std::vector<ControlId> card;
  std::optional<ControlId> centre;
  std::optional<ControlId> seek;
  for (const ControlView& view : controls) {
    if (!view.focusable) {
      continue;
    }
    if (view.id == ControlId::kSeekBar) {
      seek = view.id;
    } else if (view.id == ControlId::kReplayCentre) {
      centre = view.id;
    } else if (IsUpNext(view.id)) {
      card.push_back(view.id);
    } else {
      row.push_back(view.id);
    }
  }
  std::vector<FocusEdges> edges;
  const auto first_in_row =
      row.empty() ? std::nullopt : std::optional{row.front()};
  const auto first_in_card =
      card.empty() ? std::nullopt : std::optional{card.front()};
  const auto below_card = seek ? seek : first_in_row;
  if (centre) {
    FocusEdges edge;
    edge.id = *centre;
    edge.down = first_in_card ? first_in_card : below_card;
    edges.push_back(edge);
  }
  AppendSideways(card, control_bar_rtl, centre, below_card, edges);
  const auto over_seek = first_in_card ? first_in_card : centre;
  if (seek) {
    FocusEdges edge;
    edge.id = *seek;
    edge.up = over_seek;
    edge.down = first_in_row;
    edges.push_back(edge);
  }
  const auto above_row = seek ? seek : over_seek;
  AppendSideways(row, control_bar_rtl, above_row, std::nullopt, edges);
  return edges;
}

std::optional<ControlId> NearestFocusable(
    const std::vector<ControlView>& controls, ControlId from) {
  const auto origin = std::ranges::find_if(
      controls, [from](const ControlView& view) { return view.id == from; });
  const auto size = static_cast<std::ptrdiff_t>(controls.size());
  const std::ptrdiff_t center =
      origin == controls.end() ? 0 : origin - controls.begin();
  for (std::ptrdiff_t distance = 0; distance < size; ++distance) {
    for (const std::ptrdiff_t index : {center + distance, center - distance}) {
      if (index >= 0 && index < size &&
          controls[static_cast<std::size_t>(index)].focusable) {
        return controls[static_cast<std::size_t>(index)].id;
      }
    }
  }
  return std::nullopt;
}

}
