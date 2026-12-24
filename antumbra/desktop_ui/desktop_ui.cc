#include "lux/desktop_ui/desktop_ui.h"

#include <SDL3/SDL_events.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "lux/design_tokens/design_tokens.h"
#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_publisher.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/interface_fonts.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/system_fallback.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/desktop/video/window_presenter.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/system_fonts.h"
#include "umbra/player/text_track.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {

absl::StatusOr<std::unique_ptr<DesktopUi>> DesktopUi::Create(
    penumbra::desktop::WindowPresenter& presenter, umbra::ui::UiDriver& driver,
    const DesktopUiOptions& options) {
  std::unique_ptr<DesktopUi> ui(new DesktopUi(presenter, driver, options));
  absl::StatusOr<InterfaceFonts> fonts = BuildInterfaceFonts(nullptr, nullptr);
  if (!fonts.ok()) {
    return fonts.status();
  }
  ui->shared_face_ = fonts->face;
  ui->shaper_ = fonts->shaper;
  absl::StatusOr<std::shared_ptr<UiOverlayBuilder>> overlay =
      UiOverlayBuilder::Create(ui->shared_face_);
  if (!overlay.ok()) {
    return overlay.status();
  }
  ui->overlay_ = *std::move(overlay);
  ui->overlay_->SetInterfaceFaces(fonts->face, fonts->system_face);
  ui->overlay_->SetBeforeBuild([view = ui.get()] {
    const PresentationGeometry geometry = view->Geometry();
    if (view->snapshot_ != nullptr && geometry != view->geometry_) {
      view->ComposeFrame(geometry);
    }
  });
  presenter.SetOverlaySource(ui->overlay_);
  return ui;
}

DesktopUi::DesktopUi(penumbra::desktop::WindowPresenter& presenter,
                     umbra::ui::UiDriver& driver,
                     const DesktopUiOptions& options)
    : presenter_(presenter),
      driver_(driver),
      options_(options),
      tokens_(design_tokens::Resolve(options.context, options.overrides)),
      catalogue_(options.locale) {}

DesktopUi::~DesktopUi() {
  if (overlay_ != nullptr) {
    overlay_->SetBeforeBuild({});
  }
  presenter_.SetOverlaySource(nullptr);
}

void DesktopUi::SetTokens(const design_tokens::Context& context,
                          const design_tokens::Overrides& overrides) {
  options_.context = context;
  options_.overrides = overrides;
  tokens_ = design_tokens::Resolve(context, overrides);
}

void DesktopUi::SetMotion(design_tokens::Motion motion) {
  if (options_.context.motion == motion) {
    return;
  }
  design_tokens::Context context = options_.context;
  context.motion = motion;
  SetTokens(context, options_.overrides);
}

absl::Status DesktopUi::ApplyInterfaceFonts(
    std::shared_ptr<const std::vector<std::uint8_t>> inherited,
    std::shared_ptr<const std::vector<std::uint8_t>> system) {
  absl::StatusOr<InterfaceFonts> fonts =
      BuildInterfaceFonts(inherited, system, system_fallback_);
  if (!fonts.ok()) {
    return fonts.status();
  }
  inherited_font_ = std::move(inherited);
  system_font_ = std::move(system);
  shared_face_ = fonts->face;
  shaper_ = fonts->shaper;
  overlay_->SetInterfaceFaces(fonts->face, fonts->system_face,
                              system_fallback_);
  return absl::OkStatus();
}

absl::Status DesktopUi::SetInterfaceFont(std::vector<std::uint8_t> data) {
  return ApplyInterfaceFonts(
      data.empty()
          ? nullptr
          : std::make_shared<const std::vector<std::uint8_t>>(std::move(data)),
      system_font_);
}

absl::Status DesktopUi::SetSystemFont(std::vector<std::uint8_t> data) {
  return ApplyInterfaceFonts(
      inherited_font_,
      data.empty()
          ? nullptr
          : std::make_shared<const std::vector<std::uint8_t>>(std::move(data)));
}

absl::Status DesktopUi::SetSystemFontProvider(
    std::shared_ptr<const penumbra::SystemFontProvider> provider) {
  if (provider == system_font_provider_) {
    return absl::OkStatus();
  }
  system_font_provider_ = std::move(provider);
  system_fallback_ =
      system_font_provider_ == nullptr
          ? nullptr
          : std::make_shared<const SystemFallback>(system_font_provider_);
  return ApplyInterfaceFonts(inherited_font_, system_font_);
}

void DesktopUi::SetCaptionFonts(CaptionFontAttachments attachments) {
  if (caption_fonts_->Attachments() != attachments) {
    caption_fonts_ = std::make_shared<CaptionFonts>(std::move(attachments));
  }
}

void DesktopUi::SetCaptionCues(std::vector<umbra::player::TextCue> cues,
                               std::int64_t media_time_us,
                               std::vector<std::string> languages) {
  caption_cues_ = std::move(cues);
  caption_languages_ = std::move(languages);
  caption_media_time_us_ = media_time_us;
}

void DesktopUi::SetCaptionBitmaps(
    std::vector<std::shared_ptr<const umbra::player::BitmapCue>> bitmaps) {
  caption_bitmaps_ = std::move(bitmaps);
}

void DesktopUi::SetCaptionPreferences(
    penumbra::CaptionPreferences preferences) {
  caption_preferences_ = preferences;
}

void DesktopUi::SetCaptionLayout(const CaptionLayoutOptions& options) {
  caption_layout_ = options;
}

void DesktopUi::SetAccessibilityBridge(
    std::unique_ptr<AccessibilityBridge> bridge) {
  accessibility_ = std::make_unique<AccessibilityPublisher>(std::move(bridge));
}

bool DesktopUi::HandleAccessibilityRequest(
    const AccessibilityRequest& request) {
  if (accessibility_ == nullptr) {
    return false;
  }
  std::optional<umbra::ui::Intent> intent = accessibility_->Resolve(request);
  if (!intent.has_value()) {
    return false;
  }
  driver_.Dispatch(umbra::ui::Input{*std::move(intent)});
  return true;
}

bool DesktopUi::HandleEvent(const SDL_Event& event,
                            std::span<const std::string> seek_devices) {
  const bool chrome_visible =
      snapshot_ != nullptr && snapshot_->modes.chrome_visible;
  const bool fullscreen =
      std::holds_alternative<umbra::ui::presentation::Fullscreen>(
          driver_.State().presentation);
  if (std::holds_alternative<umbra::ui::ad::Break>(driver_.State().ad)) {
    seek_devices = {};
  }
  std::vector<umbra::ui::Input> inputs = translator_.Translate(
      event, layout_, chrome_visible, fullscreen, seek_devices);
  const bool handled = !inputs.empty();
  for (umbra::ui::Input& input : inputs) {
    driver_.Dispatch(std::move(input));
  }
  return handled;
}

bool DesktopUi::Frame(std::int64_t now_us) {
  std::shared_ptr<const umbra::ui::ViewModel> taken = driver_.TakeSnapshot();
  if (taken != nullptr) {
    snapshot_ = std::move(taken);
  }
  frame_time_us_ = now_us;
  if (snapshot_ == nullptr || !ComposeFrame(Geometry())) {
    return false;
  }
  if (accessibility_ != nullptr) {
    accessibility_->Publish(*snapshot_, layout_, catalogue_);
  }
  const umbra::ui::SeekBarSection& seek = snapshot_->seek_bar;
  animating_ = snapshot_->modes.spinner || !fade_.Settled() ||
               seek.scrub.has_value() ||
               (snapshot_->modes.chrome_visible && seek.playhead.rate != 0);
  return animating_;
}

DesktopUi::PresentationGeometry DesktopUi::Geometry() const {
  return {.target = presenter_.TargetPixels(),
          .video = presenter_.VideoRect(),
          .density = presenter_.PixelDensity()};
}

bool DesktopUi::ComposeFrame(const PresentationGeometry& geometry) {
  const auto& [pixels, video, density] = geometry;
  if (pixels.width <= 0 || pixels.height <= 0 || !std::isfinite(density) ||
      density <= 0) {
    return false;
  }
  geometry_ = geometry;
  const Size logical{static_cast<float>(pixels.width) / density,
                     static_cast<float>(pixels.height) / density};
  LayoutInput layout_input;
  layout_input.viewport = logical;
  layout_input.view_model = snapshot_.get();
  layout_input.tokens = &tokens_;
  layout_input.shaper = shaper_.get();
  layout_input.catalogue = &catalogue_;
  layout_ = ComputeLayout(layout_input);
  const Style style = StyleOf(tokens_);
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout_;
  input.tokens = &tokens_;
  input.shaper = shaper_.get();
  input.catalogue = &catalogue_;
  input.now_us = frame_time_us_;
  input.interaction = translator_.GetInteraction();
  input.chrome_alpha =
      fade_.Advance(snapshot_->modes.chrome_visible, frame_time_us_, style);
  input.viewport = logical;
  input.video_rect = Rect{static_cast<float>(video.x) / density,
                          static_cast<float>(video.y) / density,
                          static_cast<float>(video.width) / density,
                          static_cast<float>(video.height) / density};
  input.pixel_density = density;
  input.caption_fonts = caption_fonts_.get();
  input.caption_languages = caption_languages_;
  input.captions = &caption_cues_;
  input.caption_bitmaps = &caption_bitmaps_;
  input.media_time_us = caption_media_time_us_;
  input.caption_preferences = caption_preferences_;
  input.caption_layout = caption_layout_;
  draw_list_ = Compose(input);
  overlay_->SetDrawList(draw_list_, caption_fonts_);
  return true;
}

}
