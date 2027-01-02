#ifndef UMBRA_UI_PLAYER_MENU_H_
#define UMBRA_UI_PLAYER_MENU_H_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "umbra/ui/types.h"
#include "umbra/ui/ui_player.h"

namespace umbra::ui {

enum class PlayerMenuAction : std::uint8_t {
  kNone,
  kSelectAudio,
  kSelectQuality,
  kAutomaticQuality,
  kSelectText,
  kHideText,
  kSetRate,
  kTogglePictureInPicture,
  kToggleMute,
  kShowStatistics,
  kSetVideoRange,
  kSetVideoCodec,
};

struct CompactMenuControls {
  bool picture_in_picture = false;
  bool mute = false;
  bool muted = false;
  bool statistics = false;
};

struct MenuDetail {
  bool detailed = false;
  bool panel = false;
  bool quality_bars = false;
};

struct PlayerMenuChoice {
  PlayerMenuAction action = PlayerMenuAction::kNone;
  std::string track_id;
  double rate = 0;
  RangePreference range = RangePreference::kAuto;
  QualityCodec codec = QualityCodec::kUnknown;
  friend bool operator==(const PlayerMenuChoice&,
                         const PlayerMenuChoice&) = default;
};

[[nodiscard]] std::string QualityLabel(const QualityOption& option);
[[nodiscard]] std::string BestVariantId(const TrackCatalogue& tracks,
                                        std::string_view member_id,
                                        bool display_hdr);
[[nodiscard]] std::shared_ptr<const MenuNode> BuildPlayerMenu(
    const TrackCatalogue& tracks, std::string_view manual_quality_id,
    CompactMenuControls compact = {}, bool live = false, bool themed = false,
    bool display_hdr = false, MenuDetail detail = {});
[[nodiscard]] PlayerMenuChoice ParsePlayerMenuChoice(std::string_view item_id);

}

#endif
