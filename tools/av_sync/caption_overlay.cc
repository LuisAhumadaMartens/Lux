#include "caption_overlay.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/embedded_font.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_shaper.h"
#include "penumbra/desktop/av_sync_capture.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "umbra/player/webvtt_parser.h"
#include "umbra/theme/resolver.h"
#include "umbra/theme/theme_files.h"

namespace lux::tools {

namespace {

constexpr double kMicrosecondsPerMillisecond = 1000.0;

}

CaptionOverlay::CaptionOverlay(
    std::shared_ptr<const penumbra::desktop::AvSyncCapture> capture,
    double playback_rate)
    : capture_(std::move(capture)),
      playback_rate_(playback_rate),
      fonts_(std::make_shared<desktop_ui::CaptionFonts>(nullptr)) {}

absl::StatusOr<std::shared_ptr<CaptionOverlay>> CaptionOverlay::Create(
    std::string_view webvtt,
    std::shared_ptr<const penumbra::desktop::AvSyncCapture> capture,
    double playback_rate) {
  if (capture == nullptr || !std::isfinite(playback_rate) ||
      playback_rate <= 0) {
    return absl::InvalidArgumentError("invalid caption overlay arguments");
  }
  std::shared_ptr<CaptionOverlay> overlay(
      new CaptionOverlay(std::move(capture), playback_rate));
  umbra::player::WebVttResult parsed =
      umbra::player::WebVttParser::Parse(webvtt);
  if (parsed.cues.empty()) {
    return absl::InvalidArgumentError("the caption file has no cues");
  }
  overlay->cues_ = std::move(parsed.cues);
  const absl::StatusOr<desktop_ui::DesktopTheme> theme =
      desktop_ui::OpenDesktopTheme(desktop_ui::ThemeRequest{});
  if (!theme.ok()) {
    return theme.status();
  }
  std::vector<umbra::theme::Diagnostic> diagnostics;
  const std::shared_ptr<const umbra::theme::ResolvedTheme> resolved =
      theme->resolver->Resolve(umbra::theme::Selection{}, diagnostics);
  if (resolved == nullptr) {
    return absl::InternalError("the default theme cannot be resolved");
  }
  overlay->style_ = desktop_ui::StyleOf(*resolved);
  absl::StatusOr<std::unique_ptr<desktop_ui::FontFace>> face =
      desktop_ui::FontFace::Create(desktop_ui::EmbeddedFontData());
  if (!face.ok()) {
    return face.status();
  }
  absl::StatusOr<std::unique_ptr<desktop_ui::TextShaper>> shaper =
      desktop_ui::TextShaper::Create(desktop_ui::EmbeddedFontData());
  if (!shaper.ok()) {
    return shaper.status();
  }
  overlay->shaper_ = *std::move(shaper);
  absl::StatusOr<std::shared_ptr<desktop_ui::UiOverlayBuilder>> builder =
      desktop_ui::UiOverlayBuilder::Create(
          std::shared_ptr<const desktop_ui::FontFace>(*std::move(face)));
  if (!builder.ok()) {
    return builder.status();
  }
  overlay->builder_ = *std::move(builder);
  return overlay;
}

absl::StatusOr<penumbra::desktop::OverlayFrame> CaptionOverlay::BuildOverlay(
    const penumbra::desktop::OverlayTargetInfo& target) {
  if (target.pixels.width <= 0 || target.pixels.height <= 0 ||
      !std::isfinite(target.pixel_density) || target.pixel_density <= 0) {
    return absl::InvalidArgumentError("invalid caption overlay target");
  }
  const float density = target.pixel_density;
  const desktop_ui::Size viewport{
      static_cast<float>(target.pixels.width) / density,
      static_cast<float>(target.pixels.height) / density};
  desktop_ui::LayoutInput layout_input;
  layout_input.viewport = viewport;
  layout_input.view_model = &view_model_;
  layout_input.style = &style_;
  layout_input.shaper = shaper_.get();
  layout_input.catalogue = &catalogue_;
  const desktop_ui::Layout layout = desktop_ui::ComputeLayout(layout_input);
  desktop_ui::FrameInput input;
  input.view_model = &view_model_;
  input.layout = &layout;
  input.style = &style_;
  input.shaper = shaper_.get();
  input.catalogue = &catalogue_;
  input.viewport = viewport;
  input.video_rect = desktop_ui::Rect{0, 0, viewport.width, viewport.height};
  input.pixel_density = density;
  input.caption_fonts = fonts_.get();
  input.captions = &cues_;
  input.media_time_us =
      static_cast<std::int64_t>(capture_->CaptureTimeMilliseconds() *
                                playback_rate_ * kMicrosecondsPerMillisecond);
  builder_->SetDrawList(desktop_ui::Compose(input), fonts_);
  return builder_->BuildOverlay(target);
}

}
