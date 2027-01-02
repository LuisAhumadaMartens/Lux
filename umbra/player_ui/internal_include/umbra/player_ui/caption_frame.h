#ifndef UMBRA_PLAYER_UI_CAPTION_FRAME_H_
#define UMBRA_PLAYER_UI_CAPTION_FRAME_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "umbra/player/player.h"
#include "umbra/player/text_track.h"

namespace umbra::text {
class CaptionStyleStore;
}

namespace umbra::player_ui {

struct CaptionFrameInfo {
  std::uint64_t version = 0;
  bool changed = false;
  std::size_t showing = 0;
  std::size_t cue_count = 0;
};

struct CaptionBitmap {
  std::size_t track = 0;
  player::SharedBitmapCue cue;
};

class CaptionFrameProjector {
 public:
  explicit CaptionFrameProjector(player::Player& player);
  CaptionFrameProjector(const CaptionFrameProjector&) = delete;
  CaptionFrameProjector& operator=(const CaptionFrameProjector&) = delete;
  ~CaptionFrameProjector();

  CaptionFrameInfo Take();

  [[nodiscard]] const std::string& Json() const { return json_; }

  [[nodiscard]] text::CaptionStyleStore& CaptionStyles() {
    return *caption_styles_;
  }

  [[nodiscard]] player::SharedBitmapCue Bitmap(std::size_t track,
                                               std::uint64_t id) const;

 private:
  player::Player* player_;
  std::unique_ptr<text::CaptionStyleStore> caption_styles_;
  std::uint64_t version_ = 0;
  std::size_t cue_count_ = 0;
  std::size_t showing_ = 0;
  std::string fingerprint_;
  std::string json_;
  std::vector<CaptionBitmap> bitmaps_;
};

}

#endif
