#include "umbra/ui/view_model_json.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "umbra/base/number_format.h"
#include "umbra/theme/layout.h"
#include "umbra/ui/animation.h"
#include "umbra/ui/error_facts.h"
#include "umbra/ui/state.h"
#include "umbra/ui/statistics.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace umbra::ui {
namespace {

template <class... Fs>
struct Overloaded : Fs... {
  using Fs::operator()...;
};
template <class... Fs>
Overloaded(Fs...) -> Overloaded<Fs...>;

constexpr std::string_view kHex = "0123456789abcdef";
constexpr std::string_view kReplacement = "\\ufffd";

std::size_t SequenceLength(std::string_view text, std::size_t offset) {
  const auto lead = static_cast<unsigned char>(text[offset]);
  std::size_t length = 0;
  if (lead >= 0xc2 && lead <= 0xdf) {
    length = 2;
  } else if (lead >= 0xe0 && lead <= 0xef) {
    length = 3;
  } else if (lead >= 0xf0 && lead <= 0xf4) {
    length = 4;
  }
  if (length == 0 || length > text.size() - offset) {
    return 0;
  }
  for (std::size_t index = 1; index < length; ++index) {
    const auto next = static_cast<unsigned char>(text[offset + index]);
    if (next < 0x80 || next > 0xbf) {
      return 0;
    }
    if (index == 1 &&
        ((lead == 0xe0 && next < 0xa0) || (lead == 0xed && next >= 0xa0) ||
         (lead == 0xf0 && next < 0x90) || (lead == 0xf4 && next >= 0x90))) {
      return 0;
    }
  }
  return length;
}

void AppendEscaped(std::string_view value, std::string& text) {
  for (std::size_t offset = 0; offset < value.size();) {
    const auto byte = static_cast<unsigned char>(value[offset]);
    if (byte == '"' || byte == '\\') {
      text += '\\';
      text += static_cast<char>(byte);
      ++offset;
    } else if (byte < 0x20) {
      text += "\\u00";
      text += kHex[(byte >> 4U) & 15U];
      text += kHex[byte & 15U];
      ++offset;
    } else if (byte < 0x80) {
      text += static_cast<char>(byte);
      ++offset;
    } else if (const std::size_t length = SequenceLength(value, offset);
               length != 0) {
      text.append(value.substr(offset, length));
      offset += length;
    } else {
      text += kReplacement;
      ++offset;
    }
  }
}

template <class E, std::size_t N>
std::string_view Name(const std::array<std::string_view, N>& names, E value) {
  return names.at(static_cast<std::size_t>(value));
}

constexpr std::array<std::string_view, 5> kControlKinds{
    "button", "toggle_button", "slider", "menu_button", "custom"};
constexpr std::array<std::string_view, 6> kRoles{
    "button",   "slider",        "menu",
    "menuitem", "menuitemradio", "menuitemcheckbox"};
constexpr std::array<std::string_view, 3> kSlots{"progress", "leading",
                                                 "trailing"};
constexpr std::array<std::string_view, 3> kLayouts{"desktop", "mobile", "tv"};
constexpr std::array<std::string_view, 3> kFits{"contain", "cover", "stretch"};
constexpr std::array<std::string_view, 2> kFillModes{"solid", "ambient"};
constexpr std::array<std::string_view, 3> kProgressRests{"hidden", "line",
                                                         "buffered"};
constexpr std::array<std::string_view, 3> kProgressWakes{"always", "hover",
                                                         "proximity"};
constexpr std::array<std::string_view, 3> kProgressKnobs{"always", "awake",
                                                         "never"};
constexpr std::array<std::string_view, 2> kProgressSegments{"none", "chapters"};
constexpr std::array<std::string_view, 3> kProgressPreviews{"none", "time",
                                                            "thumbnail"};
constexpr std::array<std::string_view, 5> kTimeModes{
    "elapsed_total", "elapsed_remaining", "split_total", "split_remaining",
    "remaining"};
constexpr std::array<std::string_view, 4> kCentrePlays{"none", "bare", "disc",
                                                       "glass"};
constexpr std::array<std::string_view, 2> kIdleModes{"hidden", "progress"};
constexpr std::array<std::string_view, 2> kPoliteness{"polite", "assertive"};
constexpr std::array<std::string_view, 2> kOwners{"ui", "provider"};
constexpr std::array<std::string_view, 3> kSkips{"not_skippable", "waiting",
                                                 "available"};
constexpr std::array<std::string_view, 4> kAdPhases{"loading", "playing",
                                                    "paused", "buffering"};
constexpr std::array<std::string_view, 3> kPresentations{"inline", "fullscreen",
                                                         "picture_in_picture"};
constexpr std::array<std::string_view, 3> kSeverities{"recoverable", "degraded",
                                                      "fatal"};
constexpr std::array<std::string_view, 7> kPhases{
    "idle", "loading", "playing", "paused", "buffering", "ended", "error"};
constexpr std::array<std::string_view, 3> kMenuKinds{"submenu", "choice",
                                                     "toggle"};
constexpr std::array<std::string_view, 7> kVideoCodecs{
    "unknown", "h264", "hevc", "av1", "vp9", "vp8", "theora"};
constexpr std::array<std::string_view, 4> kVideoRanges{"sdr", "pq", "hlg",
                                                       "dolby-vision"};

std::string ControlName(const std::vector<ControlView>& controls,
                        ControlId id) {
  const ControlView* control = FindControl(controls, id);
  return control == nullptr ? "?" + std::to_string(static_cast<int>(id))
                            : control->name;
}

void WriteOptionalId(JsonWriter& out, const std::vector<ControlView>& controls,
                     const std::optional<ControlId>& id) {
  if (id) {
    out.String(ControlName(controls, *id));
  } else {
    out.Null();
  }
}

void WriteArgs(JsonWriter& out, const std::vector<TextArg>& args) {
  out.Begin('{');
  for (const TextArg& arg : args) {
    out.Key(arg.name);
    std::visit(
        Overloaded{[&out](std::int64_t value) { out.Int(value); },
                   [&out](double value) { out.Double(value); },
                   [&out](const std::string& value) { out.String(value); }},
        arg.value);
  }
  out.End('}');
}

std::string_view DirectionName(Direction direction) {
  switch (direction) {
    case Direction::kUp:
      return "up";
    case Direction::kDown:
      return "down";
    case Direction::kLeft:
      return "left";
    case Direction::kRight:
      return "right";
  }
  return "";
}

std::string_view ResultName(StatisticsCodeResult result) {
  switch (result) {
    case StatisticsCodeResult::kPending:
      return "pending";
    case StatisticsCodeResult::kWrong:
      return "wrong";
    case StatisticsCodeResult::kAccepted:
      return "accepted";
  }
  return "";
}

void WriteStatistics(JsonWriter& out, const StatisticsView& statistics) {
  out.Key("statistics");
  out.Begin('{');
  out.Key("holding");
  out.Bool(statistics.holding);
  if (statistics.code) {
    out.Key("code");
    out.Begin('{');
    out.Key("entered");
    out.Begin('[');
    for (const Direction direction : statistics.code->entered) {
      out.String(DirectionName(direction));
    }
    out.End(']');
    out.Key("result");
    out.String(ResultName(statistics.code->result));
    out.Key("touch");
    out.Bool(statistics.code->touch);
    out.End('}');
  }
  out.Key("panel");
  out.Bool(statistics.panel);
  out.End('}');
}

void WriteControl(JsonWriter& out, const ControlView& control) {
  out.Begin('{');
  out.Key("control_id");
  out.Int(static_cast<std::int64_t>(control.id));
  out.Key("name");
  out.String(control.name);
  out.Key("kind");
  out.String(Name(kControlKinds, control.kind));
  out.Key("role");
  out.String(Name(kRoles, control.role));
  out.Key("slot");
  out.String(Name(kSlots, control.slot));
  out.Key("visible");
  out.Bool(control.visible);
  out.Key("enabled");
  out.Bool(control.enabled);
  out.Key("focusable");
  out.Bool(control.focusable);
  out.Key("pressed");
  if (control.pressed) {
    out.Bool(*control.pressed);
  } else {
    out.Null();
  }
  out.Key("expanded");
  if (control.expanded) {
    out.Bool(*control.expanded);
  } else {
    out.Null();
  }
  out.Key("label_key");
  out.String(control.label_key);
  out.Key("icon_token");
  out.String(control.icon_token);
  if (control.role == Role::kSlider) {
    out.Key("value_min");
    out.Double(control.value_min);
    out.Key("value_max");
    out.Double(control.value_max);
    out.Key("value_now");
    out.Double(control.value_now);
  }
  if (control.value_text) {
    out.Key("value_text");
    out.Begin('{');
    out.Key("key");
    out.String(control.value_text->key);
    out.Key("args");
    WriteArgs(out, control.value_text->args);
    out.End('}');
  }
  out.End('}');
}

void WriteErrorDetails(JsonWriter& out, const ErrorDetails& details) {
  out.Begin('{');
  out.Key("open");
  out.Bool(details.open);
  out.Key("rows");
  out.Begin('[');
  for (const ErrorRow& row : details.rows) {
    out.Begin('{');
    out.Key("label_key");
    out.String(row.label_key);
    out.Key("value");
    out.String(row.value);
    out.Key("limit");
    out.Int(row.limit);
    out.End('}');
  }
  out.End(']');
  out.End('}');
}

void WriteMenuVideo(JsonWriter& out, const MenuVideo& video) {
  out.Begin('{');
  out.Key("width");
  out.Int(video.width);
  out.Key("height");
  out.Int(video.height);
  out.Key("frame_rate");
  out.Double(video.frame_rate);
  out.Key("codec");
  out.String(Name(kVideoCodecs, video.codec));
  out.Key("range");
  out.String(Name(kVideoRanges, video.range));
  out.Key("bitrate_bps");
  out.Int(video.bitrate_bps);
  out.End('}');
}

void WriteMenuNode(JsonWriter& out, const MenuNode& node) {
  out.Begin('{');
  out.Key("id");
  out.String(node.id);
  out.Key("label_key");
  out.String(node.label_key);
  out.Key("kind");
  out.String(Name(kMenuKinds, node.kind));
  out.Key("selected");
  out.Bool(node.selected);
  if (!node.label_args.empty()) {
    out.Key("label_args");
    WriteArgs(out, node.label_args);
  }
  if (node.video.has_value()) {
    out.Key("video");
    WriteMenuVideo(out, *node.video);
  }
  if (!node.group.empty()) {
    out.Key("group");
    out.String(node.group);
  }
  if (!node.body.empty()) {
    out.Key("body");
    out.String(node.body);
  }
  if (node.percentage.has_value()) {
    out.Key("percentage");
    out.Int(*node.percentage);
  }
  if (node.answer != MenuAnswerState::kNone) {
    out.Key("answer");
    out.String(node.answer == MenuAnswerState::kCorrect ? "correct" : "wrong");
  }
  if (node.action) {
    out.Key("action");
    out.Bool(true);
  }
  if (node.disabled) {
    out.Key("disabled");
    out.Bool(true);
  }
  out.Key("children");
  out.Begin('[');
  for (const MenuNode& child : node.children) {
    WriteMenuNode(out, child);
  }
  out.End(']');
  out.End('}');
}

void WriteRange(JsonWriter& out, const TimeRange& range) {
  out.Begin('[');
  out.Int(range.start_us);
  out.Int(range.end_us);
  out.End(']');
}

void WriteControlsSection(JsonWriter& out, const ViewModel& vm) {
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(vm.controls.version));
  out.Key("items");
  out.Begin('[');
  for (const ControlView& control : vm.controls.controls) {
    WriteControl(out, control);
  }
  out.End(']');
  out.End('}');
}

void WriteMenuSection(JsonWriter& out, const ViewModel& vm) {
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(vm.menu.version));
  out.Key("open");
  out.Bool(vm.menu.open);
  if (vm.menu.plugin) {
    out.Key("plugin");
    out.Bool(true);
  }
  out.Key("path");
  out.Begin('[');
  for (const std::uint32_t index : vm.menu.path) {
    out.Int(index);
  }
  out.End(']');
  out.Key("highlighted");
  out.Int(vm.menu.highlighted);
  if (vm.menu.category != 0) {
    out.Key("category");
    out.Int(vm.menu.category);
  }
  out.Key("root");
  if (vm.menu.root) {
    WriteMenuNode(out, *vm.menu.root);
  } else {
    out.Null();
  }
  out.End('}');
}

void WriteChapters(JsonWriter& out, const std::vector<Chapter>& chapters) {
  out.Key("chapters");
  out.Begin('[');
  for (const Chapter& chapter : chapters) {
    out.Begin('{');
    out.Key("start_us");
    out.Int(chapter.start_us);
    out.Key("end_us");
    out.Int(chapter.end_us);
    out.Key("title");
    out.String(chapter.title);
    out.End('}');
  }
  out.End(']');
}

void WriteAdPlayback(JsonWriter& out, const AdPlayback& ad) {
  out.Key("ad");
  out.Begin('{');
  out.Key("position_us");
  out.Int(ad.playhead.position_us);
  out.Key("rate");
  out.Double(ad.playhead.rate);
  out.Key("anchor_us");
  out.Int(ad.playhead.anchor_us);
  out.Key("duration_us");
  if (ad.duration_us) {
    out.Int(*ad.duration_us);
  } else {
    out.Null();
  }
  out.End('}');
}

void WriteSeekBarSection(JsonWriter& out, const ViewModel& vm) {
  const SeekBarSection& seek = vm.seek_bar;
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(seek.version));
  out.Key("playhead");
  out.Begin('{');
  out.Key("position_us");
  out.Int(seek.playhead.position_us);
  out.Key("rate");
  out.Double(seek.playhead.rate);
  out.Key("anchor_us");
  out.Int(seek.playhead.anchor_us);
  out.End('}');
  out.Key("duration_us");
  out.Int(seek.duration_us);
  out.Key("duration_known");
  out.Bool(seek.duration_known);
  out.Key("live");
  out.Bool(seek.live);
  out.Key("at_live_edge");
  out.Bool(seek.at_live_edge);
  if (seek.live_offset_us) {
    out.Key("live_offset_us");
    out.Int(*seek.live_offset_us);
  }
  out.Key("window_us");
  WriteRange(out, TimeRange{.start_us = seek.window_start_us,
                            .end_us = seek.window_end_us});
  out.Key("buffered_us");
  out.Begin('[');
  for (const TimeRange& range : seek.buffered) {
    WriteRange(out, range);
  }
  out.End(']');
  out.Key("ad_markers");
  out.Begin('[');
  for (const AdTimelineMarker& marker : seek.ad_markers) {
    out.Begin('{');
    out.Key("start_us");
    out.Int(marker.start_us);
    out.Key("duration_us");
    out.Int(marker.duration_us);
    out.Key("occupies");
    out.String(marker.range ? "range" : "point");
    out.Key("style");
    out.String(marker.style == AdMarkerStyle::kPrimary ? "primary"
                                                       : "highlight");
    out.Key("played");
    out.Bool(marker.played);
    out.End('}');
  }
  out.End(']');
  if (!seek.chapters.empty()) {
    WriteChapters(out, seek.chapters);
  }
  if (seek.ad) {
    WriteAdPlayback(out, *seek.ad);
  }
  out.Key("scrub");
  if (seek.scrub) {
    out.Begin('{');
    out.Key("fraction");
    out.Double(seek.scrub->fraction);
    out.Key("position_us");
    out.Int(seek.scrub->position_us);
    out.End('}');
  } else {
    out.Null();
  }
  out.End('}');
}

void WriteFocusSection(JsonWriter& out, const ViewModel& vm) {
  const auto& controls = vm.controls.controls;
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(vm.focus.version));
  out.Key("target");
  WriteOptionalId(out, controls, vm.focus.target);
  out.Key("restore");
  out.String(ControlName(controls, vm.focus.restore));
  out.Key("edges");
  out.Begin('[');
  for (const FocusEdges& edges : vm.focus.edges) {
    out.Begin('{');
    out.Key("id");
    out.String(ControlName(controls, edges.id));
    out.Key("up");
    WriteOptionalId(out, controls, edges.up);
    out.Key("down");
    WriteOptionalId(out, controls, edges.down);
    out.Key("left");
    WriteOptionalId(out, controls, edges.left);
    out.Key("right");
    WriteOptionalId(out, controls, edges.right);
    out.End('}');
  }
  out.End(']');
  out.End('}');
}

void WriteAnnouncementsSection(JsonWriter& out, const ViewModel& vm) {
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(vm.announcements.version));
  out.Key("queue");
  out.Begin('[');
  for (const Announcement& item : vm.announcements.queue) {
    out.Begin('{');
    out.Key("sequence");
    out.Int(static_cast<std::int64_t>(item.sequence));
    out.Key("key");
    out.String(item.key);
    out.Key("args");
    WriteArgs(out, item.args);
    out.Key("politeness");
    out.String(Name(kPoliteness, item.politeness));
    out.End('}');
  }
  out.End(']');
  out.End('}');
}

constexpr std::array<std::string_view, 6> kLayoutItems{
    "progress", "spacer", "time_primary", "time_secondary", "title", "slot"};

void WriteControlIds(JsonWriter& out, const std::vector<ControlView>& controls,
                     const std::vector<ControlId>& ids) {
  out.Begin('[');
  for (const ControlId id : ids) {
    out.String(ControlName(controls, id));
  }
  out.End(']');
}

void WriteLayoutItem(JsonWriter& out, const std::vector<ControlView>& controls,
                     const LayoutItemView& item) {
  out.Begin('{');
  out.Key("item");
  out.String(Name(kLayoutItems, item.kind));
  if (item.kind == theme::LayoutItemKind::kSlot) {
    out.Key("slot");
    out.String(item.slot);
  }
  out.Key("grow");
  out.Bool(item.grow);
  if (item.kind == theme::LayoutItemKind::kSlot ||
      item.kind == theme::LayoutItemKind::kProgress) {
    out.Key("controls");
    WriteControlIds(out, controls, item.controls);
  }
  out.End('}');
}

void WriteLayoutRegion(JsonWriter& out,
                       const std::vector<ControlView>& controls,
                       const LayoutRegionView& region) {
  out.Begin('{');
  out.Key("region");
  out.String(region.name);
  out.Key("surface");
  if (region.surface.empty()) {
    out.Null();
  } else {
    out.String(region.surface);
  }
  out.Key("rows");
  out.Begin('[');
  for (const LayoutRowView& row : region.rows) {
    out.Begin('[');
    for (const LayoutItemView& item : row.items) {
      WriteLayoutItem(out, controls, item);
    }
    out.End(']');
  }
  out.End(']');
  out.End('}');
}

void WriteModesFailures(JsonWriter& out, const ModesSection& modes) {
  out.Key("error");
  if (modes.error) {
    out.Begin('{');
    out.Key("code");
    out.Int(static_cast<std::int64_t>(modes.error->code));
    out.Key("retryable");
    out.Bool(modes.error->retryable);
    if (modes.error->details) {
      out.Key("details");
      WriteErrorDetails(out, *modes.error->details);
    }
    out.End('}');
  } else {
    out.Null();
  }
  out.Key("warning");
  if (modes.warning) {
    out.Begin('{');
    out.Key("code");
    out.Int(static_cast<std::int64_t>(modes.warning->code));
    out.Key("severity");
    out.String(Name(kSeverities, modes.warning->severity));
    out.Key("retryable");
    out.Bool(modes.warning->retryable);
    out.Key("sequence");
    out.Int(static_cast<std::int64_t>(modes.warning->sequence));
    out.End('}');
  } else {
    out.Null();
  }
}

void WriteModesSection(JsonWriter& out, const ViewModel& vm) {
  const ModesSection& modes = vm.modes;
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(modes.version));
  out.Key("phase");
  out.String(Name(kPhases, modes.phase));
  out.Key("spinner");
  out.Bool(modes.spinner);
  WriteModesFailures(out, modes);
  out.Key("notice");
  if (modes.notice) {
    out.Begin('{');
    const bool warned = modes.notice->kind == NoticeKind::kWarning;
    out.Key("code");
    out.Int(warned ? static_cast<std::int64_t>(modes.notice->code) : 0);
    out.Key("sequence");
    out.Int(static_cast<std::int64_t>(modes.notice->sequence));
    if (!warned) {
      out.Key("kind");
      out.String(modes.notice->kind == NoticeKind::kConnectionLost
                     ? "connection_lost"
                     : "connection_restored");
    }
    out.End('}');
  } else {
    out.Null();
  }
  if (modes.reconnecting) {
    out.Key("reconnecting");
    out.Begin('{');
    out.Key("attempt");
    out.Int(modes.reconnecting->attempt);
    out.Key("attempts");
    out.Int(modes.reconnecting->attempt_limit);
    out.End('}');
  }
  out.Key("chrome_visible");
  out.Bool(modes.chrome_visible);
  if (modes.chrome_waiting_for_tv_input) {
    out.Key("chrome_waiting_for_tv_input");
    out.Bool(true);
  }
  if (modes.statistics) {
    WriteStatistics(out, *modes.statistics);
  }
  if (modes.skip) {
    out.Key("skip");
    out.Begin('{');
    out.Key("side");
    out.String(modes.skip->backwards ? "back" : "forward");
    out.Key("seconds");
    out.Int(modes.skip->seconds);
    out.Key("sequence");
    out.Int(static_cast<std::int64_t>(modes.skip->sequence));
    out.End('}');
  }
  if (modes.live_ended) {
    out.Key("live_ended");
    out.String("notice.live_ended");
  }
  if (modes.up_next_seconds) {
    out.Key("up_next");
    out.Begin('{');
    out.Key("countdown_seconds");
    out.Int(*modes.up_next_seconds);
    out.Key("label_key");
    out.String(*modes.up_next_seconds > 0 ? "notice.up_next_in"
                                          : "notice.up_next");
    out.End('}');
  }
  out.Key("ad");
  out.Begin('{');
  out.Key("active");
  out.Bool(modes.ad_active);
  out.Key("owner");
  out.String(Name(kOwners, modes.ad_owner));
  out.Key("skip");
  out.String(Name(kSkips, modes.ad_skip));
  out.Key("phase");
  out.String(Name(kAdPhases, modes.ad_phase));
  out.Key("provider_owns_skip");
  out.Bool(modes.ad_provider_owns_skip);
  out.Key("show_countdown");
  out.Bool(modes.ad_show_countdown);
  out.Key("show_pod_position");
  out.Bool(modes.ad_show_pod_position);
  out.Key("countdown_seconds");
  out.Int(modes.ad_countdown_seconds);
  out.Key("pod_index");
  out.Int(modes.ad_pod_index);
  out.Key("pod_size");
  out.Int(modes.ad_pod_size);
  out.End('}');
  out.Key("presentation");
  out.String(Name(kPresentations, modes.presentation));
  out.Key("pip");
  out.Begin('{');
  out.Key("suspended");
  out.Bool(modes.suspended);
  out.Key("held");
  out.Bool(modes.pip_held);
  out.Key("restore");
  out.String(Name(kPresentations, modes.pip_restore));
  out.Key("captions_mirrored");
  out.Bool(modes.captions_mirrored);
  out.End('}');
  out.Key("layout");
  out.String(Name(kLayouts, modes.layout));
  out.Key("rtl");
  out.Bool(modes.rtl);
  out.Key("control_bar_rtl");
  out.Bool(modes.control_bar_rtl);
  out.Key("video_fit");
  out.String(Name(kFits, modes.video_fit));
  out.Key("video_fill_mode");
  out.String(Name(kFillModes, modes.video_fill_mode));
  out.Key("video_fill_color");
  out.String(modes.video_fill_color);
  out.Key("picture_aspect_ratio");
  if (modes.picture_aspect_ratio) {
    out.Begin('{');
    out.Key("width");
    out.Int(modes.picture_aspect_ratio->width);
    out.Key("height");
    out.Int(modes.picture_aspect_ratio->height);
    out.End('}');
  } else {
    out.Null();
  }
  out.End('}');
}

}

void JsonWriter::Begin(char open) {
  Separate();
  text_ += open;
  stack_.push_back(false);
}

void JsonWriter::End(char close) {
  const bool had_items = stack_.back();
  stack_.pop_back();
  if (had_items) {
    Newline();
  }
  text_ += close;
}

void JsonWriter::Key(std::string_view key) {
  Separate();
  text_ += '"';
  AppendEscaped(key, text_);
  text_ += style_ == JsonStyle::kIndented ? "\": " : "\":";
  after_key_ = true;
}

void JsonWriter::String(std::string_view value) {
  Separate();
  text_ += '"';
  AppendEscaped(value, text_);
  text_ += '"';
}

void JsonWriter::Raw(std::string_view value) {
  Separate();
  text_ += value;
}

void JsonWriter::Int(std::int64_t value) { Raw(std::to_string(value)); }

void JsonWriter::Bool(bool value) { Raw(value ? "true" : "false"); }

void JsonWriter::Null() { Raw("null"); }

void JsonWriter::Double(double value) {
  if (!std::isfinite(value)) {
    Null();
    return;
  }
  Raw(base::FormatShortest(value));
}

std::string JsonWriter::Take() {
  if (style_ == JsonStyle::kIndented) {
    text_ += '\n';
  }
  return std::move(text_);
}

void JsonWriter::Separate() {
  if (after_key_) {
    after_key_ = false;
    return;
  }
  if (stack_.empty()) {
    return;
  }
  if (stack_.back()) {
    text_ += ',';
  }
  stack_.back() = true;
  Newline();
}

void JsonWriter::Newline() {
  if (style_ != JsonStyle::kIndented) {
    return;
  }
  text_ += '\n';
  text_.append(stack_.size() * 2, ' ');
}

std::string_view SectionName(Section section) {
  constexpr std::array<std::string_view, 6> kNames{
      "controls", "menu", "seek_bar", "focus", "announcements", "modes"};
  return kNames.at(static_cast<std::size_t>(section));
}

std::string_view PresentationName(PresentationMode mode) {
  return Name(kPresentations, mode);
}

std::uint64_t SectionVersion(const ViewModel& view_model, Section section) {
  switch (section) {
    case Section::kControls:
      return view_model.controls.version;
    case Section::kMenu:
      return view_model.menu.version;
    case Section::kSeekBar:
      return view_model.seek_bar.version;
    case Section::kFocus:
      return view_model.focus.version;
    case Section::kAnnouncements:
      return view_model.announcements.version;
    case Section::kModes:
      return view_model.modes.version;
  }
  return 0;
}

void WriteSection(JsonWriter& out, const ViewModel& view_model,
                  Section section) {
  switch (section) {
    case Section::kControls:
      WriteControlsSection(out, view_model);
      break;
    case Section::kMenu:
      WriteMenuSection(out, view_model);
      break;
    case Section::kSeekBar:
      WriteSeekBarSection(out, view_model);
      break;
    case Section::kFocus:
      WriteFocusSection(out, view_model);
      break;
    case Section::kAnnouncements:
      WriteAnnouncementsSection(out, view_model);
      break;
    case Section::kModes:
      WriteModesSection(out, view_model);
      break;
  }
}

void WriteLayoutSection(JsonWriter& out, const ViewModel& view_model) {
  const LayoutSection& layout = view_model.layout;
  const auto& controls = view_model.controls.controls;
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(layout.version));
  out.Key("active");
  out.Bool(layout.active);
  out.Key("name");
  out.String(layout.name);
  out.Key("regions");
  out.Begin('[');
  for (const LayoutRegionView& region : layout.regions) {
    WriteLayoutRegion(out, controls, region);
  }
  out.End(']');
  out.Key("ad_band");
  WriteControlIds(out, controls, layout.ad_band);
  if (layout.spacing) {
    out.Key("spacing");
    out.Begin('{');
    out.Key("gap_px");
    out.Int(layout.spacing->gap_px);
    out.Key("button_gap_px");
    out.Int(layout.spacing->button_gap_px);
    out.Key("row_gap_px");
    out.Int(layout.spacing->row_gap_px);
    out.Key("side_px");
    out.Int(layout.spacing->side_px);
    out.Key("bottom_px");
    out.Int(layout.spacing->bottom_px);
    if (layout.spacing->captions_px > 0) {
      out.Key("captions_px");
      out.Int(layout.spacing->captions_px);
    }
    out.End('}');
  }
  if (layout.shadows) {
    out.Key("shadows");
    out.Bool(true);
  }
  if (layout.glass != ControlGlass::kFull) {
    out.Key("glass");
    out.String(layout.glass == ControlGlass::kInset ? "inset" : "awake");
  }
  if (layout.centre_play != CentrePlay::kNone) {
    out.Key("centre_play");
    out.String(Name(kCentrePlays, layout.centre_play));
  }
  if (layout.volume_direction == VolumeDirection::kUpwards) {
    out.Key("volume_direction");
    out.String("upwards");
  }
  if (layout.skip_feedback != SkipFeedback::kIcon) {
    out.Key("skip_feedback");
    out.String(layout.skip_feedback == SkipFeedback::kNumber ? "number"
                                                             : "arrow");
  }
  if (layout.spinner_size_px > 0) {
    out.Key("spinner_size_px");
    out.Int(layout.spinner_size_px);
  }
  out.End('}');
}

void WriteSizeSection(JsonWriter& out, const ViewModel& view_model) {
  const SizeSection& size = view_model.size;
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(size.version));
  out.Key("active");
  out.Bool(size.active);
  out.Key("mode");
  out.String(size.mode == SizeMode::kDynamic ? "dynamic" : "fixed");
  out.Key("latched");
  out.Bool(size.latched);
  out.Key("aspect_ratio");
  out.Begin('{');
  out.Key("width");
  out.Int(size.ratio.width);
  out.Key("height");
  out.Int(size.ratio.height);
  out.End('}');
  out.End('}');
}

std::string SizeSectionToJson(const ViewModel& view_model) {
  JsonWriter out(JsonStyle::kCompact);
  WriteSizeSection(out, view_model);
  return out.Take();
}

void WriteProgressSection(JsonWriter& out, const ViewModel& view_model) {
  const ProgressSection& progress = view_model.progress;
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(progress.version));
  out.Key("visible");
  out.Bool(progress.visible);
  out.Key("awake");
  out.Bool(progress.awake);
  out.Key("rest");
  out.String(Name(kProgressRests, progress.rest));
  out.Key("wake");
  out.String(Name(kProgressWakes, progress.wake));
  out.Key("proximity_px");
  out.Int(progress.proximity_px);
  out.Key("knob");
  out.String(Name(kProgressKnobs, progress.knob));
  out.Key("segments");
  out.String(Name(kProgressSegments, progress.segments));
  if (progress.ad_marks == AdMarks::kDot) {
    out.Key("ad_marks");
    out.String("dot");
  }
  out.Key("preview");
  out.String(Name(kProgressPreviews, progress.preview));
  out.Key("idle");
  out.String(Name(kIdleModes, progress.idle));
  out.Key("time_mode");
  out.String(Name(kTimeModes, progress.time_mode));
  out.Key("time_toggle");
  out.Bool(progress.time_toggle);
  if (progress.time_separator != TimeSeparator::kSlash) {
    out.Key("time_separator");
    out.String(progress.time_separator == TimeSeparator::kBar ? "bar" : "dot");
  }
  if (progress.style) {
    out.Key("rest_height_px");
    out.Int(progress.style->rest_height_px);
    out.Key("awake_height_px");
    out.Int(progress.style->awake_height_px);
    out.Key("rest_opacity");
    out.Double(progress.style->rest_opacity);
    out.Key("near_opacity");
    out.Double(progress.style->near_opacity);
    out.Key("show_buffered");
    out.Bool(progress.style->show_buffered);
  }
  if (progress.bottom_shade) {
    out.Key("bottom_shade");
    out.Begin('{');
    out.Key("height");
    out.Double(progress.bottom_shade->height);
    out.Key("rest_strength");
    out.Double(progress.bottom_shade->rest_strength);
    out.Key("near_strength");
    out.Double(progress.bottom_shade->near_strength);
    out.Key("smallest_height");
    out.Double(progress.bottom_shade->smallest_height);
    out.End('}');
  }
  out.End('}');
}

std::string ProgressSectionToJson(const ViewModel& view_model) {
  JsonWriter out(JsonStyle::kCompact);
  WriteProgressSection(out, view_model);
  return out.Take();
}

std::string LayoutSectionToJson(const ViewModel& view_model) {
  JsonWriter out(JsonStyle::kCompact);
  WriteLayoutSection(out, view_model);
  return out.Take();
}

void WriteAnimationSection(JsonWriter& out, const ViewModel& view_model) {
  const AnimationSection& animations = view_model.animations;
  const auto& controls = view_model.controls.controls;
  out.Begin('{');
  out.Key("version");
  out.Int(static_cast<std::int64_t>(animations.version));
  out.Key("give_way");
  out.Bool(animations.give_way);
  out.Key("starts");
  out.Begin('[');
  for (const AnimationStart& start : animations.starts) {
    out.Begin('{');
    out.Key("sequence");
    out.Int(static_cast<std::int64_t>(start.sequence));
    out.Key("slot");
    out.String(AnimationSlotName(start.slot));
    out.Key("direction");
    out.String(AnimationDirectionName(start.direction));
    out.Key("mirrored");
    out.Bool(start.mirrored);
    out.Key("at_end");
    out.Bool(start.at_end);
    out.Key("reduced");
    out.Bool(start.reduced);
    if (start.tv) {
      out.Key("tv");
      out.Bool(true);
    }
    out.Key("at_us");
    out.Int(start.at_us);
    out.Key("control");
    if (start.control) {
      out.String(ControlName(controls, *start.control));
    } else {
      out.Null();
    }
    out.Key("from");
    out.String(start.from);
    out.Key("to");
    out.String(start.to);
    out.End('}');
  }
  out.End(']');
  out.Key("loops");
  out.Begin('[');
  for (const AnimationLoop& loop : animations.loops) {
    out.Begin('{');
    out.Key("slot");
    out.String(AnimationSlotName(loop.slot));
    out.Key("static_icon");
    out.Bool(loop.static_icon);
    out.Key("reduced");
    out.Bool(loop.reduced);
    if (loop.tv) {
      out.Key("tv");
      out.Bool(true);
    }
    out.End('}');
  }
  out.End(']');
  out.End('}');
}

std::string AnimationSectionToJson(const ViewModel& view_model) {
  JsonWriter out(JsonStyle::kCompact);
  WriteAnimationSection(out, view_model);
  return out.Take();
}

std::string SectionToJson(const ViewModel& view_model, Section section) {
  JsonWriter out(JsonStyle::kCompact);
  WriteSection(out, view_model, section);
  return out.Take();
}

}
