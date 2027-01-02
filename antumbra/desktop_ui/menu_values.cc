#include "lux/desktop_ui/menu_values.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/strings.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::MenuItemKind;
using umbra::ui::MenuNode;
using umbra::ui::MenuVideo;

constexpr std::string_view kQuality = "quality";
constexpr std::string_view kAutomaticQuality = "quality:auto";
constexpr std::string_view kAutomaticPicture = "picture:auto";
constexpr std::string_view kUsualSpeed = "speed:1";
constexpr std::int32_t kFullHdLines = 1080;
constexpr std::int32_t kUltraHdLines = 2160;
constexpr std::int64_t kBitsPerTenthMegabit = 100'000;
constexpr std::string_view kBarsGroup = "menu.quality";

std::string_view CodecName(umbra::ui::QualityCodec codec) {
  switch (codec) {
    case umbra::ui::QualityCodec::kH264:
      return "H.264";
    case umbra::ui::QualityCodec::kHevc:
      return "HEVC";
    case umbra::ui::QualityCodec::kAv1:
      return "AV1";
    case umbra::ui::QualityCodec::kVp9:
      return "VP9";
    case umbra::ui::QualityCodec::kVp8:
      return "VP8";
    case umbra::ui::QualityCodec::kTheora:
      return "Theora";
    case umbra::ui::QualityCodec::kUnknown:
      break;
  }
  return "";
}

const MenuNode* ChosenIn(const MenuNode& submenu) {
  const auto chosen =
      std::ranges::find_if(submenu.children, [](const MenuNode& child) {
        return child.kind == MenuItemKind::kChoice && child.selected &&
               (child.group.empty() || child.group == kBarsGroup);
      });
  return chosen == submenu.children.end() ? nullptr : &*chosen;
}

std::string Resolution(const std::optional<MenuVideo>& video) {
  return video.has_value() && video->height > 0
             ? absl::StrCat(video->height, "p")
             : std::string();
}

std::string_view ResolutionTag(const std::optional<MenuVideo>& video) {
  const std::int32_t lines = video.has_value() ? video->height : 0;
  if (lines == kUltraHdLines) {
    return "4K";
  }
  return lines == kFullHdLines ? "HD" : "";
}

std::string Range(const std::optional<MenuVideo>& video) {
  if (!video.has_value()) {
    return {};
  }
  return video->range == umbra::ui::QualityRange::kSdr ? "SDR" : "HDR";
}

std::optional<MenuVideo> PlayingIn(const MenuNode& level) {
  const auto quality =
      std::ranges::find(level.children, kQuality, &MenuNode::id);
  if (quality == level.children.end()) {
    return std::nullopt;
  }
  const MenuNode* const chosen = ChosenIn(*quality);
  return chosen == nullptr ? std::nullopt : chosen->video;
}

}

MenuRowText MenuRowTextOf(const MenuNode& item, const MenuNode& level,
                          const StringCatalogue& catalogue, bool detailed) {
  const auto label = [&catalogue](const MenuNode& node) {
    return catalogue.Resolve(node.label_key, node.label_args);
  };
  MenuRowText text{.label = label(item), .value = {}, .tag = {}};
  if (item.kind != MenuItemKind::kSubmenu) {
    if (item.id == kAutomaticQuality) {
      text.value = Resolution(item.video);
    } else {
      text.tag = ResolutionTag(item.video);
      if (detailed && item.video.has_value()) {
        text.value = MegabitsText(item.video->bitrate_bps);
      }
    }
    return text;
  }
  const MenuNode* const chosen = ChosenIn(item);
  if (chosen == nullptr) {
    return text;
  }
  const std::optional<MenuVideo> playing = PlayingIn(level);
  const std::string range = Range(playing);
  std::string now;
  if (chosen->id == kAutomaticQuality) {
    now = Resolution(playing);
  } else if (chosen->id == kAutomaticPicture) {
    now = range;
  }
  if (!now.empty()) {
    text.value =
        catalogue.Resolve("menu.quality.auto_now",
                          {umbra::ui::TextArg{.name = "value", .value = now}});
  } else if (chosen->id == kUsualSpeed) {
    text.value = catalogue.Resolve("menu.speed.normal", {});
  } else {
    text.value = label(*chosen);
  }
  if (item.id == kQuality && range == "HDR") {
    text.tag = range;
  }
  return text;
}

std::string MenuPercent(const StringCatalogue& catalogue, std::uint8_t value) {
  return catalogue.Resolve(
      "value.percent",
      {umbra::ui::TextArg{.name = "percent",
                          .value = static_cast<std::int64_t>(value)}});
}

std::string MegabitsText(std::int64_t bits_per_second) {
  if (bits_per_second <= 0) {
    return {};
  }
  const std::int64_t tenths =
      (bits_per_second + (kBitsPerTenthMegabit / 2)) / kBitsPerTenthMegabit;
  return absl::StrCat(tenths / 10, ".", tenths % 10, " Mbit/s");
}

std::string PlayingText(const std::optional<MenuVideo>& video) {
  if (!video.has_value()) {
    return {};
  }
  std::string text = Resolution(video);
  absl::StrAppend(&text, text.empty() ? "" : " ", Range(video));
  const std::string_view codec = CodecName(video->codec);
  if (!codec.empty()) {
    absl::StrAppend(&text, ", ", codec);
  }
  const std::string rate = MegabitsText(video->bitrate_bps);
  if (!rate.empty()) {
    absl::StrAppend(&text, ", ", rate);
  }
  return text;
}

std::string BarText(const std::optional<MenuVideo>& video,
                    const std::string& label) {
  if (!video.has_value() || video->height <= 0) {
    return label;
  }
  return video->height == kUltraHdLines ? std::string("4K")
                                        : absl::StrCat(video->height);
}

}
