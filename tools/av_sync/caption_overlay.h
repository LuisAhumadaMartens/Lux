#ifndef LUX_TOOLS_AV_SYNC_CAPTION_OVERLAY_H_
#define LUX_TOOLS_AV_SYNC_CAPTION_OVERLAY_H_

#include <cstddef>
#include <memory>
#include <string_view>
#include <vector>

#include "absl/status/statusor.h"
#include "lux/design_tokens/design_tokens.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/text_shaper.h"
#include "penumbra/desktop/av_sync_capture.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "umbra/player/text_track.h"
#include "umbra/ui/view_model.h"

namespace lux::tools {

class CaptionOverlay final : public penumbra::desktop::OverlaySource {
 public:
  static absl::StatusOr<std::shared_ptr<CaptionOverlay>> Create(
      std::string_view webvtt,
      std::shared_ptr<const penumbra::desktop::AvSyncCapture> capture,
      double playback_rate);

  CaptionOverlay(const CaptionOverlay&) = delete;
  CaptionOverlay& operator=(const CaptionOverlay&) = delete;
  ~CaptionOverlay() override = default;

  absl::StatusOr<penumbra::desktop::OverlayFrame> BuildOverlay(
      const penumbra::desktop::OverlayTargetInfo& target) override;

  [[nodiscard]] std::size_t CueCount() const { return cues_.size(); }

 private:
  CaptionOverlay(
      std::shared_ptr<const penumbra::desktop::AvSyncCapture> capture,
      double playback_rate);

  std::shared_ptr<const penumbra::desktop::AvSyncCapture> capture_;
  double playback_rate_;
  std::vector<umbra::player::TextCue> cues_;
  std::unique_ptr<desktop_ui::TextShaper> shaper_;
  std::shared_ptr<desktop_ui::UiOverlayBuilder> builder_;
  std::shared_ptr<desktop_ui::CaptionFonts> fonts_;
  design_tokens::Tokens tokens_;
  desktop_ui::StringCatalogue catalogue_;
  umbra::ui::ViewModel view_model_;
};

}

#endif
