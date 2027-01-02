#include "umbra/ui/player_menu.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "umbra/ui/types.h"
#include "umbra/ui/ui_player.h"

namespace umbra::ui {
namespace {

constexpr std::string_view kAudioPrefix = "audio:";
constexpr std::string_view kQualityPrefix = "quality:track:";
constexpr std::string_view kAutomaticItem = "quality:auto";
constexpr std::string_view kTextPrefix = "captions:track:";
constexpr std::string_view kTextOffItem = "captions:off";
constexpr std::string_view kPictureInPictureItem = "control:pip";
constexpr std::string_view kMuteItem = "control:mute";
constexpr std::string_view kStatisticsItem = "control:statistics";
constexpr std::string_view kSpeedPrefix = "speed:";
constexpr std::string_view kSlowSpeed = "speed:0.75";
constexpr double kRateTolerance = 1e-6;
constexpr double kRateLabelSteps = 100;
constexpr std::string_view kRangeSubmenu = "picture";
constexpr std::string_view kCodecSubmenu = "codec";
constexpr std::string_view kBarsGroup = "menu.quality";
constexpr std::string_view kRangeGroup = "menu.picture";
constexpr std::string_view kCodecGroup = "menu.codec";

struct RangeChoice {
  std::string_view id;
  RangePreference range;
  std::string_view label;
};

constexpr std::array<RangeChoice, 3> kRanges{{
    {.id = "picture:auto", .range = RangePreference::kAuto, .label = ""},
    {.id = "picture:hdr", .range = RangePreference::kHdr, .label = "HDR"},
    {.id = "picture:sdr", .range = RangePreference::kSdr, .label = "SDR"},
}};

struct CodecChoice {
  std::string_view id;
  QualityCodec codec;
  std::string_view label;
};

constexpr std::array<CodecChoice, 5> kCodecs{{
    {.id = "codec:auto", .codec = QualityCodec::kUnknown, .label = ""},
    {.id = "codec:h264", .codec = QualityCodec::kH264, .label = "H.264"},
    {.id = "codec:hevc", .codec = QualityCodec::kHevc, .label = "HEVC"},
    {.id = "codec:av1", .codec = QualityCodec::kAv1, .label = "AV1"},
    {.id = "codec:vp9", .codec = QualityCodec::kVp9, .label = "VP9"},
}};

struct SpeedChoice {
  std::string_view id;
  double rate;
  std::string_view label;
};

constexpr std::array<SpeedChoice, 6> kSpeeds{{
    {.id = "speed:0.5", .rate = 0.5, .label = "0.5\u00d7"},
    {.id = "speed:0.75", .rate = 0.75, .label = "0.75\u00d7"},
    {.id = "speed:1", .rate = 1.0, .label = ""},
    {.id = "speed:1.25", .rate = 1.25, .label = "1.25\u00d7"},
    {.id = "speed:1.5", .rate = 1.5, .label = "1.5\u00d7"},
    {.id = "speed:2", .rate = 2.0, .label = "2\u00d7"},
}};
constexpr std::int64_t kBitsPerKilobit = 1000;
constexpr std::int64_t kKilobitsPerMegabit = 1000;

std::vector<TextArg> Literal(std::string text) {
  return {TextArg{.name = "text", .value = std::move(text)}};
}

std::string BitrateText(std::int64_t bits_per_second) {
  const std::int64_t kilobits = bits_per_second / kBitsPerKilobit;
  if (kilobits >= kKilobitsPerMegabit) {
    const std::int64_t tenths = kilobits / (kKilobitsPerMegabit / 10);
    return absl::StrCat(tenths / 10, ".", tenths % 10, " Mbps");
  }
  return absl::StrCat(kilobits, " kbps");
}

std::string AudioLabel(const AudioOption& option) {
  if (!option.label.empty()) {
    return option.label;
  }
  if (!option.language.empty()) {
    return option.language;
  }
  return option.id;
}

std::string TextLabel(const TextOption& option) {
  if (!option.label.empty()) {
    return option.label;
  }
  if (!option.language.empty()) {
    return option.language;
  }
  return option.id;
}

bool IsHdr(QualityRange range) { return range != QualityRange::kSdr; }

int CodecEfficiency(QualityCodec codec) {
  switch (codec) {
    case QualityCodec::kAv1:
      return 5;
    case QualityCodec::kHevc:
      return 4;
    case QualityCodec::kVp9:
      return 3;
    case QualityCodec::kH264:
      return 2;
    case QualityCodec::kVp8:
      return 1;
    case QualityCodec::kTheora:
    case QualityCodec::kUnknown:
      return 0;
  }
  return 0;
}

bool MatchesPreference(const QualityOption& option, RangePreference range) {
  switch (range) {
    case RangePreference::kAuto:
      return true;
    case RangePreference::kHdr:
      return IsHdr(option.range);
    case RangePreference::kSdr:
      return !IsHdr(option.range);
  }
  return true;
}

auto VariantRank(const QualityOption& option, const TrackCatalogue& tracks,
                 bool display_hdr) {
  const bool hdr_shown = display_hdr && tracks.hdr_output_allowed;
  return std::make_tuple(
      option.playable, MatchesPreference(option, tracks.video.range),
      tracks.video.codec == QualityCodec::kUnknown ||
          option.codec == tracks.video.codec,
      IsHdr(option.range) == hdr_shown, CodecEfficiency(option.codec),
      option.frame_rate, option.bitrate_bps);
}

struct QualityGroup {
  const QualityOption* best = nullptr;
  std::vector<const QualityOption*> members;
};

bool AnyPlayable(const std::vector<QualityOption>& quality) {
  return std::ranges::any_of(quality, &QualityOption::playable);
}

std::vector<QualityGroup> GroupQualities(const TrackCatalogue& tracks,
                                         bool display_hdr) {
  const bool hide_unplayable = AnyPlayable(tracks.quality);
  std::vector<QualityGroup> groups;
  for (const QualityOption& option : tracks.quality) {
    const auto group =
        std::ranges::find_if(groups, [&option](const QualityGroup& candidate) {
          return option.height > 0 &&
                 candidate.members.front()->height == option.height;
        });
    if (group == groups.end()) {
      groups.push_back({.best = nullptr, .members = {&option}});
    } else {
      group->members.push_back(&option);
    }
  }
  for (QualityGroup& group : groups) {
    group.best = *std::ranges::max_element(
        group.members, {}, [&](const QualityOption* option) {
          return VariantRank(*option, tracks, display_hdr);
        });
  }
  if (hide_unplayable) {
    std::erase_if(groups, [](const QualityGroup& group) {
      return !group.best->playable;
    });
  }
  return groups;
}

std::vector<std::string> QualityLabels(
    const std::vector<QualityGroup>& groups) {
  std::vector<std::string> base;
  base.reserve(groups.size());
  for (const QualityGroup& group : groups) {
    base.push_back(QualityLabel(*group.best));
  }
  std::vector<std::string> labels = base;
  for (std::size_t index = 0; index < groups.size(); ++index) {
    if (std::count(base.begin(), base.end(), base[index]) > 1 &&
        groups[index].best->bitrate_bps > 0) {
      labels[index] = absl::StrCat(
          base[index], " (", BitrateText(groups[index].best->bitrate_bps), ")");
    }
  }
  return labels;
}

MenuVideo VideoOf(const QualityOption& option) {
  return MenuVideo{.width = option.width,
                   .height = option.height,
                   .frame_rate = option.frame_rate,
                   .codec = option.codec,
                   .range = option.range,
                   .bitrate_bps = option.bitrate_bps};
}

MenuNode Submenu(std::string id, std::string label_key) {
  return MenuNode{.id = std::move(id),
                  .label_key = std::move(label_key),
                  .kind = MenuItemKind::kSubmenu,
                  .selected = false,
                  .children = {},
                  .label_args = {},
                  .video = std::nullopt};
}

MenuNode Choice(std::string id, std::string label_key, bool selected,
                std::vector<TextArg> label_args) {
  return MenuNode{.id = std::move(id),
                  .label_key = std::move(label_key),
                  .kind = MenuItemKind::kChoice,
                  .selected = selected,
                  .children = {},
                  .label_args = std::move(label_args),
                  .video = std::nullopt};
}

MenuNode QualitySubmenu(const TrackCatalogue& tracks,
                        const std::vector<QualityGroup>& groups,
                        std::string_view manual_quality_id) {
  const bool manual = std::ranges::any_of(
      tracks.quality, [manual_quality_id](const QualityOption& option) {
        return option.id == manual_quality_id;
      });
  MenuNode submenu = Submenu("quality", "menu.quality");
  submenu.children.push_back(
      Choice(std::string(kAutomaticItem), "menu.quality.auto", !manual, {}));
  const auto current =
      std::ranges::find_if(tracks.quality, &QualityOption::current);
  if (current != tracks.quality.end()) {
    submenu.children.back().video = VideoOf(*current);
  }
  const std::vector<std::string> labels = QualityLabels(groups);
  for (std::size_t index = 0; index < groups.size(); ++index) {
    const QualityGroup& group = groups[index];
    const bool selected =
        manual &&
        std::ranges::any_of(group.members,
                            [manual_quality_id](const QualityOption* option) {
                              return option->id == manual_quality_id;
                            });
    submenu.children.push_back(
        Choice(absl::StrCat(kQualityPrefix, group.best->id), "menu.literal",
               selected, Literal(labels[index])));
    submenu.children.back().video = VideoOf(*group.best);
  }
  return submenu;
}

std::optional<MenuNode> RangeSubmenu(const TrackCatalogue& tracks) {
  bool hdr = false;
  bool sdr = false;
  for (const QualityOption& option : tracks.quality) {
    if (option.playable) {
      hdr = hdr || IsHdr(option.range);
      sdr = sdr || !IsHdr(option.range);
    }
  }
  if (!hdr || !sdr) {
    return std::nullopt;
  }
  MenuNode submenu = Submenu(std::string(kRangeSubmenu), "menu.picture");
  for (const RangeChoice& choice : kRanges) {
    const bool selected = tracks.video.range == choice.range;
    if (choice.label.empty()) {
      submenu.children.push_back(
          Choice(std::string(choice.id), "menu.quality.auto", selected, {}));
      const auto current =
          std::ranges::find_if(tracks.quality, &QualityOption::current);
      if (current != tracks.quality.end()) {
        submenu.children.back().video = MenuVideo{.range = current->range};
      }
    } else {
      submenu.children.push_back(Choice(std::string(choice.id), "menu.literal",
                                        selected,
                                        Literal(std::string(choice.label))));
    }
  }
  return submenu;
}

std::optional<MenuNode> CodecSubmenu(const TrackCatalogue& tracks) {
  std::vector<const CodecChoice*> offered;
  for (const CodecChoice& choice : kCodecs) {
    if (std::ranges::any_of(tracks.quality, [&](const QualityOption& option) {
          return option.playable && option.codec == choice.codec &&
                 choice.codec != QualityCodec::kUnknown;
        })) {
      offered.push_back(&choice);
    }
  }
  if (offered.size() < 2) {
    return std::nullopt;
  }
  MenuNode submenu = Submenu(std::string(kCodecSubmenu), "menu.codec");
  submenu.children.push_back(
      Choice(std::string(kCodecs.front().id), "menu.quality.auto",
             tracks.video.codec == QualityCodec::kUnknown, {}));
  for (const CodecChoice* choice : offered) {
    submenu.children.push_back(Choice(std::string(choice->id), "menu.literal",
                                      tracks.video.codec == choice->codec,
                                      Literal(std::string(choice->label))));
  }
  return submenu;
}

void AddAudio(const TrackCatalogue& tracks, MenuNode& root) {
  if (tracks.audio.size() > 1) {
    MenuNode submenu = Submenu("audio", "menu.audio");
    for (const AudioOption& option : tracks.audio) {
      submenu.children.push_back(Choice(absl::StrCat(kAudioPrefix, option.id),
                                        "menu.literal", option.selected,
                                        Literal(AudioLabel(option))));
    }
    root.children.push_back(std::move(submenu));
  }
}

void Append(MenuNode& page, const MenuNode& submenu, std::string_view group) {
  for (const MenuNode& choice : submenu.children) {
    page.children.push_back(choice);
    page.children.back().group = group;
  }
}

void AppendSegment(MenuNode& page, const MenuNode& submenu,
                   std::string_view group) {
  MenuNode ordered = submenu;
  if (group == kCodecGroup && !ordered.children.empty()) {
    std::ranges::reverse(std::next(ordered.children.begin()),
                         ordered.children.end());
  }
  Append(page, ordered, group);
}

void DrawAsBars(MenuNode& quality) {
  std::ranges::reverse(std::next(quality.children.begin()),
                       quality.children.end());
  std::ranges::rotate(quality.children, std::next(quality.children.begin()));
  for (std::size_t index = 0; index + 1 < quality.children.size(); ++index) {
    quality.children[index].group = kBarsGroup;
  }
}

void ArrangePanel(MenuDetail detail, std::optional<MenuNode>& quality,
                  std::optional<MenuNode>& range,
                  std::optional<MenuNode>& codec) {
  const bool bars = detail.quality_bars && quality.has_value();
  if (bars) {
    DrawAsBars(*quality);
    if (range) {
      AppendSegment(*quality, *range, kRangeGroup);
    }
    if (codec) {
      AppendSegment(*quality, *codec, kCodecGroup);
    }
  }
  if (codec && range) {
    AppendSegment(*range, *codec, kCodecGroup);
    codec.reset();
  } else if (codec && quality) {
    if (!bars) {
      AppendSegment(*quality, *codec, kCodecGroup);
    }
    codec.reset();
  }
}

void AddQuality(const TrackCatalogue& tracks,
                std::string_view manual_quality_id, bool display_hdr,
                bool themed, MenuDetail detail, MenuNode& root) {
  if (tracks.quality.size() <= 1) {
    return;
  }
  std::vector<QualityGroup> groups = GroupQualities(tracks, display_hdr);
  if (themed) {
    std::ranges::stable_sort(
        groups, std::greater{},
        [](const QualityGroup& group) { return group.best->height; });
  }
  std::optional<MenuNode> quality;
  if (groups.size() > 1) {
    quality = QualitySubmenu(tracks, groups, manual_quality_id);
  }
  std::optional<MenuNode> range = RangeSubmenu(tracks);
  std::optional<MenuNode> codec = CodecSubmenu(tracks);
  if (themed && !detail.detailed) {
    codec.reset();
  } else if (themed && detail.panel) {
    ArrangePanel(detail, quality, range, codec);
  }
  for (std::optional<MenuNode>* submenu : {&quality, &range, &codec}) {
    if (submenu->has_value()) {
      root.children.push_back(std::move(**submenu));
    }
  }
}

std::string RateLabel(double rate) {
  return absl::StrCat(std::round(rate * kRateLabelSteps) / kRateLabelSteps,
                      "\u00d7");
}

void AddListedSpeeds(double rate, MenuNode& speed) {
  for (const SpeedChoice& choice : kSpeeds) {
    const bool selected = std::abs(rate - choice.rate) < kRateTolerance;
    if (choice.label.empty()) {
      speed.children.push_back(
          Choice(std::string(choice.id), "menu.speed.normal", selected, {}));
    } else {
      speed.children.push_back(Choice(std::string(choice.id), "menu.literal",
                                      selected,
                                      Literal(std::string(choice.label))));
    }
  }
}

void AddThemedSpeeds(double rate, MenuNode& speed) {
  bool listed = false;
  std::size_t place = 0;
  for (const SpeedChoice& choice : kSpeeds) {
    if (choice.id == kSlowSpeed) {
      continue;
    }
    const bool selected = std::abs(rate - choice.rate) < kRateTolerance;
    listed = listed || selected;
    if (choice.rate < rate) {
      ++place;
    }
    speed.children.push_back(Choice(std::string(choice.id), "menu.literal",
                                    selected, Literal(RateLabel(choice.rate))));
  }
  if (!listed && std::isfinite(rate) && rate > 0) {
    speed.children.insert(
        speed.children.begin() + static_cast<std::ptrdiff_t>(place),
        Choice(absl::StrCat(kSpeedPrefix, rate), "menu.literal", true,
               Literal(RateLabel(rate))));
  }
}

}

std::string QualityLabel(const QualityOption& option) {
  if (option.height > 0) {
    return absl::StrCat(option.height, "p");
  }
  if (option.bitrate_bps > 0) {
    return BitrateText(option.bitrate_bps);
  }
  if (!option.label.empty()) {
    return option.label;
  }
  return option.id;
}

std::string BestVariantId(const TrackCatalogue& tracks,
                          std::string_view member_id, bool display_hdr) {
  for (const QualityGroup& group : GroupQualities(tracks, display_hdr)) {
    if (std::ranges::any_of(group.members,
                            [member_id](const QualityOption* option) {
                              return option->id == member_id;
                            })) {
      return group.best->id;
    }
  }
  return std::string(member_id);
}

std::shared_ptr<const MenuNode> BuildPlayerMenu(
    const TrackCatalogue& tracks, std::string_view manual_quality_id,
    CompactMenuControls compact, bool live, bool themed, bool display_hdr,
    MenuDetail detail) {
  MenuNode root;
  if (themed) {
    AddQuality(tracks, manual_quality_id, display_hdr, themed, detail, root);
    AddAudio(tracks, root);
  } else {
    AddAudio(tracks, root);
    AddQuality(tracks, manual_quality_id, display_hdr, themed, detail, root);
  }
  if (!tracks.text.empty()) {
    const bool showing = std::ranges::any_of(
        tracks.text, [](const TextOption& option) { return option.showing; });
    MenuNode submenu =
        Submenu("captions", themed ? "menu.subtitles" : "menu.captions");
    submenu.children.push_back(
        Choice(std::string(kTextOffItem), "menu.captions.off", !showing, {}));
    for (const TextOption& option : tracks.text) {
      submenu.children.push_back(Choice(absl::StrCat(kTextPrefix, option.id),
                                        "menu.literal", option.showing,
                                        Literal(TextLabel(option))));
    }
    root.children.push_back(std::move(submenu));
  }
  if (!live) {
    MenuNode speed = Submenu("speed", "menu.speed");
    if (themed) {
      AddThemedSpeeds(tracks.rate, speed);
    } else {
      AddListedSpeeds(tracks.rate, speed);
    }
    root.children.push_back(std::move(speed));
  }
  if (compact.picture_in_picture) {
    root.children.push_back(
        Choice(std::string(kPictureInPictureItem), "control.pip", false, {}));
  }
  if (compact.mute) {
    MenuNode mute =
        Choice(std::string(kMuteItem),
               themed && compact.muted ? "control.unmute" : "control.mute",
               !themed && compact.muted, {});
    mute.kind = MenuItemKind::kToggle;
    root.children.push_back(std::move(mute));
  }
  if (compact.statistics) {
    root.children.push_back(
        Choice(std::string(kStatisticsItem), "statistics.title", false, {}));
  }
  return std::make_shared<const MenuNode>(std::move(root));
}

PlayerMenuChoice ParsePlayerMenuChoice(std::string_view item_id) {
  if (item_id == kPictureInPictureItem) {
    return {.action = PlayerMenuAction::kTogglePictureInPicture,
            .track_id = {},
            .rate = 0,
            .range = RangePreference::kAuto,
            .codec = QualityCodec::kUnknown};
  }
  if (item_id == kStatisticsItem) {
    return {
        .action = PlayerMenuAction::kShowStatistics, .track_id = {}, .rate = 0};
  }
  if (item_id == kMuteItem) {
    return {.action = PlayerMenuAction::kToggleMute,
            .track_id = {},
            .rate = 0,
            .range = RangePreference::kAuto,
            .codec = QualityCodec::kUnknown};
  }
  for (const RangeChoice& choice : kRanges) {
    if (item_id == choice.id) {
      return PlayerMenuChoice{.action = PlayerMenuAction::kSetVideoRange,
                              .track_id = {},
                              .rate = 0,
                              .range = choice.range,
                              .codec = QualityCodec::kUnknown};
    }
  }
  for (const CodecChoice& choice : kCodecs) {
    if (item_id == choice.id) {
      return PlayerMenuChoice{.action = PlayerMenuAction::kSetVideoCodec,
                              .track_id = {},
                              .rate = 0,
                              .range = RangePreference::kAuto,
                              .codec = choice.codec};
    }
  }
  if (item_id == kAutomaticItem) {
    return PlayerMenuChoice{.action = PlayerMenuAction::kAutomaticQuality,
                            .track_id = {},
                            .rate = 0,
                            .range = RangePreference::kAuto,
                            .codec = QualityCodec::kUnknown};
  }
  if (item_id == kTextOffItem) {
    return PlayerMenuChoice{.action = PlayerMenuAction::kHideText,
                            .track_id = {},
                            .rate = 0,
                            .range = RangePreference::kAuto,
                            .codec = QualityCodec::kUnknown};
  }
  if (item_id.starts_with(kTextPrefix) && item_id.size() > kTextPrefix.size()) {
    return PlayerMenuChoice{
        .action = PlayerMenuAction::kSelectText,
        .track_id = std::string(item_id.substr(kTextPrefix.size())),
        .rate = 0,
        .range = RangePreference::kAuto,
        .codec = QualityCodec::kUnknown};
  }
  for (const SpeedChoice& choice : kSpeeds) {
    if (item_id == choice.id) {
      return PlayerMenuChoice{.action = PlayerMenuAction::kSetRate,
                              .track_id = {},
                              .rate = choice.rate,
                              .range = RangePreference::kAuto,
                              .codec = QualityCodec::kUnknown};
    }
  }
  if (item_id.starts_with(kAudioPrefix) &&
      item_id.size() > kAudioPrefix.size()) {
    return PlayerMenuChoice{
        .action = PlayerMenuAction::kSelectAudio,
        .track_id = std::string(item_id.substr(kAudioPrefix.size())),
        .rate = 0,
        .range = RangePreference::kAuto,
        .codec = QualityCodec::kUnknown};
  }
  if (item_id.starts_with(kQualityPrefix) &&
      item_id.size() > kQualityPrefix.size()) {
    return PlayerMenuChoice{
        .action = PlayerMenuAction::kSelectQuality,
        .track_id = std::string(item_id.substr(kQualityPrefix.size())),
        .rate = 0,
        .range = RangePreference::kAuto,
        .codec = QualityCodec::kUnknown};
  }
  return PlayerMenuChoice{.action = PlayerMenuAction::kNone,
                          .track_id = {},
                          .rate = 0,
                          .range = RangePreference::kAuto,
                          .codec = QualityCodec::kUnknown};
}

}
