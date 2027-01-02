#ifndef LUX_DESKTOP_UI_UP_NEXT_H_
#define LUX_DESKTOP_UI_UP_NEXT_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include "lux/desktop_ui/draw_list.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/up_next_style.h"
#include "umbra/player/text_track.h"
#include "umbra/ui/types.h"

namespace lux::desktop_ui {

[[nodiscard]] std::shared_ptr<const umbra::player::BitmapCue> UpNextPoster(
    std::span<const std::uint8_t> rgba, std::uint32_t width,
    std::uint32_t height, float shown_width = kUpNextThumbnail);

[[nodiscard]] bool UpNextCardWanted(const LayoutInput& input);

void PlaceUpNext(Layout& layout, const LayoutInput& input);

struct UpNextPaint {
  float progress = 0;
  bool counting = false;
  std::optional<umbra::ui::ControlId> focus;
  bool fill_focus = false;
  float entered = 1.0F;
  bool glass = false;
  bool television = false;
};

void PaintUpNextCard(DrawList& list, const Layout& layout, const Style& style,
                     const UpNextPaint& paint);

class UpNextClock {
 public:
  void Update(std::optional<std::int64_t> seconds, bool held,
              std::int64_t now_us);

  [[nodiscard]] float Progress() const;
  [[nodiscard]] bool Running() const { return running_; }

 private:
  std::int64_t elapsed_us_ = 0;
  std::int64_t updated_us_ = 0;
  bool running_ = false;
};

}

#endif
