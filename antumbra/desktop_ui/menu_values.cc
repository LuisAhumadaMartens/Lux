#include "lux/desktop_ui/menu_values.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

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

const MenuNode* ChosenIn(const MenuNode& submenu) {
  const auto chosen =
      std::ranges::find_if(submenu.children, [](const MenuNode& child) {
        return child.kind == MenuItemKind::kChoice && child.selected;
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
                          const StringCatalogue& catalogue) {
  const auto label = [&catalogue](const MenuNode& node) {
    return catalogue.Resolve(node.label_key, node.label_args);
  };
  MenuRowText text{.label = label(item), .value = {}, .tag = {}};
  if (item.kind != MenuItemKind::kSubmenu) {
    if (item.id == kAutomaticQuality) {
      text.value = Resolution(item.video);
    } else {
      text.tag = ResolutionTag(item.video);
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
  const std::string choice = chosen->id == kUsualSpeed
                                 ? catalogue.Resolve("menu.speed.normal", {})
                                 : label(*chosen);
  text.value =
      now.empty()
          ? choice
          : catalogue.Resolve(
                "menu.quality.auto_now",
                {umbra::ui::TextArg{.name = "value", .value = std::move(now)}});
  if (item.id == kQuality && range == "HDR") {
    text.tag = range;
  }
  return text;
}

}
