#include "lux/desktop_ui/desktop_ui.h"

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_touch.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "lux/desktop_ui/accessibility_bridge.h"
#include "lux/desktop_ui/accessibility_publisher.h"
#include "lux/desktop_ui/accessibility_tree.h"
#include "lux/desktop_ui/ad_bar.h"
#include "lux/desktop_ui/ad_motion.h"
#include "lux/desktop_ui/animation.h"
#include "lux/desktop_ui/caption_fonts.h"
#include "lux/desktop_ui/caption_motion.h"
#include "lux/desktop_ui/compose.h"
#include "lux/desktop_ui/desktop_theme.h"
#include "lux/desktop_ui/error_details_layout.h"
#include "lux/desktop_ui/error_style.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/input_translator.h"
#include "lux/desktop_ui/interface_fonts.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/notice_style.h"
#include "lux/desktop_ui/overlay_builder.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/system_fallback.h"
#include "lux/desktop_ui/theme_animator.h"
#include "lux/desktop_ui/up_next_style.h"
#include "lux/desktop_ui/volume_slider.h"
#include "penumbra/desktop/video/overlay_frame.h"
#include "penumbra/desktop/video/video_geometry.h"
#include "penumbra/desktop/video/window_presenter.h"
#include "penumbra/interface/port_types.h"
#include "penumbra/interface/system_fonts.h"
#include "umbra/observability/log.h"
#include "umbra/player/text_track.h"
#include "umbra/text/caption_style.h"
#include "umbra/theme/colour.h"
#include "umbra/theme/contexts.h"
#include "umbra/theme/feed.h"
#include "umbra/theme/section_decode.h"
#include "umbra/theme/theme_files.h"
#include "umbra/ui/animation.h"
#include "umbra/ui/driver.h"
#include "umbra/ui/input.h"
#include "umbra/ui/state.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

bool SameError(const std::optional<umbra::ui::ErrorPanel>& before,
               const std::optional<umbra::ui::ErrorPanel>& after) {
  if (before == after) {
    return true;
  }
  return before && after && before->code == after->code &&
         before->retryable == after->retryable && before->details &&
         after->details && before->details->rows == after->details->rows;
}

bool SetCursorVisible([[maybe_unused]] void* context, bool visible) {
  const bool changed = visible ? SDL_ShowCursor() : SDL_HideCursor();
  if (!changed) {
    LUX_LOG(kRender, kWarning) << "Cannot " << (visible ? "show" : "hide")
                               << " the mouse cursor: " << SDL_GetError();
  }
  return changed;
}

bool PointerInside(const SDL_Event& event, const Rect& viewport) {
  if (event.type == SDL_EVENT_MOUSE_MOTION) {
    return viewport.Contains({event.motion.x, event.motion.y});
  }
  if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
      event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
    return viewport.Contains({event.button.x, event.button.y});
  }
  return false;
}

umbra::ui::FlatMenu FlatMenuOf(std::string_view style) {
  if (style == "sheet") {
    return umbra::ui::FlatMenu::kSheet;
  }
  return style == "drawer" ? umbra::ui::FlatMenu::kDrawer
                           : umbra::ui::FlatMenu::kNone;
}

umbra::theme::Palette PaletteFor(penumbra::desktop::OverlayGamut gamut) {
  switch (gamut) {
    case penumbra::desktop::OverlayGamut::kDisplayP3:
      return umbra::theme::Palette::kDisplayP3;
    case penumbra::desktop::OverlayGamut::kRec2020:
      return umbra::theme::Palette::kRec2020;
    case penumbra::desktop::OverlayGamut::kSrgb:
      break;
  }
  return umbra::theme::Palette::kSrgb;
}

bool ChangesVolume(const SDL_Event& event, const umbra::ui::UiState& state,
                   std::span<const umbra::ui::Input> inputs) {
  return !inputs.empty() && event.type == SDL_EVENT_KEY_DOWN &&
         (event.key.key == SDLK_UP || event.key.key == SDLK_DOWN) &&
         std::get_if<umbra::ui::focus::On>(&state.focus) == nullptr &&
         !umbra::ui::MenuIsOpen(state) && !state.statistics.code.has_value();
}

std::uint16_t SlotBits(const umbra::theme::AnimationMap& animations,
                       bool television_only = false) {
  std::uint16_t bits = 0;
  for (std::size_t index = 0; index < umbra::ui::kAnimationSlotCount; ++index) {
    const auto slot = static_cast<umbra::ui::AnimationSlot>(index);
    const auto definition =
        animations.find(std::string(umbra::ui::AnimationSlotName(slot)));
    if (definition != animations.end() &&
        (!television_only || definition->second.tv != nullptr)) {
      bits |= umbra::ui::AnimationSlotBit(slot);
    }
  }
  return bits;
}

absl::StatusOr<umbra::theme::AnimationMap> AnimationsOf(
    const umbra::theme::ThemeFeed& theme) {
  return umbra::theme::DecodeAnimationsSection(theme.Bodies().at(
      static_cast<std::size_t>(umbra::theme::ThemeSection::kAnimations)));
}

absl::StatusOr<std::shared_ptr<const ThemeSources>> SourcesOf(
    const std::string& icons, umbra::theme::AnimationMap animations,
    std::uint16_t slots, bool reduced_motion, umbra::theme::Palette palette) {
  if (slots == 0) {
    return std::shared_ptr<const ThemeSources>();
  }
  auto drawings = umbra::theme::DecodeDrawingsSection(icons);
  if (!drawings.ok()) {
    return drawings.status();
  }
  auto sources = std::make_shared<ThemeSources>();
  sources->icons = std::move(drawings->icons);
  sources->decorations = std::move(drawings->decorations);
  for (std::size_t index = 0; index < umbra::ui::kAnimationSlotCount; ++index) {
    const auto slot = static_cast<umbra::ui::AnimationSlot>(index);
    if ((slots & umbra::ui::AnimationSlotBit(slot)) != 0) {
      sources->slots.emplace(umbra::ui::AnimationSlotName(slot));
    }
  }
  sources->animations = std::move(animations);
  sources->reduced_motion = reduced_motion;
  sources->palette = palette;
  return std::shared_ptr<const ThemeSources>(std::move(sources));
}

std::optional<umbra::ui::UiConfig> FittedConfig(
    const umbra::ui::UiConfig& current, Size pixels, float density) {
  if (!std::isfinite(density) || density <= 0 || pixels.width <= 0) {
    return std::nullopt;
  }
  const Size size{pixels.width / density, pixels.height / density};
  const umbra::ui::ViewportControls controls =
      ViewportControlsFor(size, current.control_spacing.has_value() &&
                                    current.layout != umbra::ui::Layout::kTv);
  if (current.viewport_controls == controls) {
    return std::nullopt;
  }
  umbra::ui::UiConfig config = current;
  config.viewport_controls = controls;
  return config;
}

absl::Status InstallThemeIcons(UiOverlayBuilder& overlay, std::string_view body,
                               const ThemeSources* sources,
                               AdSoundShapes& shapes) {
  if (sources != nullptr) {
    shapes = SplitSoundIcons(sources->icons);
    return overlay.SetIcons(sources->icons);
  }
  const auto drawings = umbra::theme::DecodeIconsSection(body);
  if (!drawings.ok()) {
    return drawings.status();
  }
  shapes = SplitSoundIcons(*drawings);
  return overlay.SetIcons(*drawings);
}

}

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
  std::shared_ptr<umbra::theme::ThemeFeed> theme = options.theme;
  if (theme == nullptr) {
    absl::StatusOr<DesktopTheme> opened = OpenDesktopTheme(ThemeRequest{});
    if (!opened.ok()) {
      return opened.status();
    }
    theme = std::move(opened->feed);
  }
  if (absl::Status themed = ui->SetTheme(std::move(theme), options.contexts);
      !themed.ok()) {
    return themed;
  }
  ui->overlay_->SetBeforeBuild(
      [view = ui.get()](const penumbra::desktop::OverlayTargetInfo& target) {
        view->FollowTarget(target);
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
      catalogue_(options.locale),
      cursor_(SetCursorVisible),
      caption_motions_(std::make_unique<CaptionMotions>()) {}

DesktopUi::~DesktopUi() {
  if (overlay_ != nullptr) {
    overlay_->SetBeforeBuild({});
  }
  presenter_.SetOverlaySource(nullptr);
}

absl::Status DesktopUi::SetTheme(std::shared_ptr<umbra::theme::ThemeFeed> theme,
                                 const umbra::theme::Contexts& contexts) {
  if (theme == nullptr) {
    return absl::InvalidArgumentError("A theme is required");
  }
  std::vector<umbra::theme::Diagnostic> diagnostics;
  umbra::theme::Contexts opposite = contexts;
  opposite.reduced_motion = !contexts.reduced_motion;
  umbra::theme::AnimationMap other_motion;
  if (theme->Select(palette_, opposite, diagnostics)) {
    absl::StatusOr<umbra::theme::AnimationMap> decoded = AnimationsOf(*theme);
    if (!decoded.ok()) {
      return decoded.status();
    }
    other_motion = *std::move(decoded);
  }
  diagnostics.clear();
  if (!theme->Select(palette_, contexts, diagnostics)) {
    return absl::InvalidArgumentError(
        diagnostics.empty() ? std::string("The theme cannot be resolved")
                            : diagnostics.front().message);
  }
  const umbra::theme::SectionBodies& bodies = theme->Bodies();
  const auto body =
      [&bodies](umbra::theme::ThemeSection section) -> const std::string& {
    return bodies.at(static_cast<std::size_t>(section));
  };
  absl::StatusOr<std::string> id =
      umbra::theme::DecodeThemeId(body(umbra::theme::ThemeSection::kPalette));
  if (!id.ok()) {
    return id.status();
  }
  const absl::StatusOr<Style> style = StyleOf(*theme, palette_);
  if (!style.ok()) {
    return style.status();
  }
  absl::StatusOr<umbra::theme::AnimationMap> animations = AnimationsOf(*theme);
  if (!animations.ok()) {
    return animations.status();
  }
  const MenuMotionTracks menu_tracks{
      .open = animations->contains(kMenuOpenAnimation),
      .page = animations->contains(kMenuPageAnimation),
      .choice = animations->contains(kMenuChoiceAnimation),
      .close = animations->contains(kMenuCloseAnimation)};
  const std::string& icons = body(umbra::theme::ThemeSection::kIcons);
  const std::uint16_t current = SlotBits(*animations);
  const std::uint16_t other = SlotBits(other_motion);
  const std::uint16_t television =
      SlotBits(contexts.reduced_motion ? other_motion : *animations, true);
  absl::StatusOr<std::shared_ptr<const ThemeSources>> sources =
      SourcesOf(icons, *std::move(animations), current | other,
                contexts.reduced_motion, palette_);
  if (!sources.ok()) {
    return sources.status();
  }
  if (icons != icons_body_) {
    if (absl::Status drawn = InstallThemeIcons(*overlay_, icons, sources->get(),
                                               ad_sound_shapes_);
        !drawn.ok()) {
      return drawn;
    }
    icons_body_ = icons;
  }
  const auto& font_body = body(umbra::theme::ThemeSection::kFonts);
  if (fonts_body_ != font_body ||
      style_.font_families != style->font_families) {
    auto stack = ReadThemeFontStack(font_body, style->font_families);
    if (!stack.ok()) {
      return stack.status();
    }
    if (auto status =
            ApplyInterfaceFonts(inherited_font_, system_font_, *stack);
        !status.ok()) {
      return status;
    }
    theme_font_stack_ = *std::move(stack);
    fonts_body_ = font_body;
  }
  options_.theme = std::move(theme);
  options_.contexts = contexts;
  theme_id_ = *std::move(id);
  style_ = *style;
  menu_motion_.SetTracks(menu_tracks);
  animator_.SetTheme(*std::move(sources));
  animated_slots_ = current | other;
  reduced_animation_slots_ = contexts.reduced_motion ? current : other;
  tv_animation_slots_ = television;
  ReportAnimatedSlots();
  return absl::OkStatus();
}

void DesktopUi::FollowTarget(
    const penumbra::desktop::OverlayTargetInfo& target) {
  const bool restyled = FollowGamut(target.gamut);
  const PresentationGeometry geometry = Geometry();
  if (snapshot_ != nullptr && (restyled || geometry != geometry_)) {
    ComposeFrame(geometry);
  }
}

bool DesktopUi::FollowGamut(penumbra::desktop::OverlayGamut gamut) {
  if (gamut == gamut_) {
    return false;
  }
  gamut_ = gamut;
  const umbra::theme::Palette previous =
      std::exchange(palette_, PaletteFor(gamut));
  if (palette_ == previous) {
    return false;
  }
  if (SetTheme(options_.theme, options_.contexts).ok()) {
    return true;
  }
  palette_ = previous;
  static_cast<void>(SetTheme(options_.theme, options_.contexts));
  return true;
}

void DesktopUi::ReportAnimatedSlots() {
  umbra::ui::UiConfig config = driver_.Config();
  config.animated_slots = animated_slots_;
  config.reduced_animation_slots = reduced_animation_slots_;
  config.tv_animation_slots = tv_animation_slots_;
  config.themed_menu = !style_.settings_menu.empty();
  config.list_menu = style_.settings_menu == "list";
  config.panel_menu = style_.settings_menu == "panel";
  config.detailed_menu = style_.detailed;
  config.flat_menu = FlatMenuOf(style_.settings_menu);
  config.statistics_in_menu = style_.statistics.in_settings;
  if (config.layout == umbra::ui::Layout::kTv &&
      std::ranges::find(config.hidden_controls, "volume") ==
          config.hidden_controls.end()) {
    config.hidden_controls.emplace_back("volume");
  }
  driver_.SetConfig(std::move(config));
}

void DesktopUi::SetReducedMotion(bool reduced) {
  if (options_.contexts.reduced_motion == reduced) {
    return;
  }
  umbra::theme::Contexts contexts = options_.contexts;
  contexts.reduced_motion = reduced;
  static_cast<void>(SetTheme(options_.theme, contexts));
}

absl::Status DesktopUi::ApplyInterfaceFonts(
    std::shared_ptr<const std::vector<std::uint8_t>> inherited,
    std::shared_ptr<const std::vector<std::uint8_t>> system,
    const ThemeFontStack& stack) {
  absl::StatusOr<InterfaceFonts> fonts =
      BuildInterfaceFonts(inherited, system, system_fallback_, stack);
  if (!fonts.ok()) {
    return fonts.status();
  }
  inherited_font_ = std::move(inherited);
  system_font_ = std::move(system);
  shared_face_ = fonts->face;
  shaper_ = fonts->shaper;
  overlay_->SetInterfaceFaces(fonts->face, fonts->system_face, system_fallback_,
                              std::move(fonts->intermediate_faces));
  return absl::OkStatus();
}

absl::Status DesktopUi::SetInterfaceFont(std::vector<std::uint8_t> data) {
  return ApplyInterfaceFonts(
      data.empty()
          ? nullptr
          : std::make_shared<const std::vector<std::uint8_t>>(std::move(data)),
      system_font_, theme_font_stack_);
}

absl::Status DesktopUi::SetSystemFont(std::vector<std::uint8_t> data) {
  return ApplyInterfaceFonts(
      inherited_font_,
      data.empty()
          ? nullptr
          : std::make_shared<const std::vector<std::uint8_t>>(std::move(data)),
      theme_font_stack_);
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
  return ApplyInterfaceFonts(inherited_font_, system_font_, theme_font_stack_);
}

void DesktopUi::SetCaptionFonts(CaptionFontAttachments attachments) {
  if (caption_fonts_->Attachments() != attachments) {
    caption_fonts_ = std::make_shared<CaptionFonts>(std::move(attachments));
  }
}

void DesktopUi::SetCaptionCues(std::vector<umbra::player::TextCue> cues,
                               std::int64_t media_time_us,
                               std::vector<std::string> languages,
                               std::vector<std::string> tracks) {
  caption_tracks_ = std::move(tracks);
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

void DesktopUi::SetCaptionAppearance(
    std::optional<umbra::text::CaptionAppearance> appearance) {
  caption_appearance_ = std::move(appearance);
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
  const auto* tree = accessibility_->Tree();
  if (layout_.error.has_value() && tree != nullptr &&
      request.id >= kAccessibleErrorActionBase &&
      request.id < kAccessibleControlBase) {
    const AccessibleNode* node = tree->Find(request.id);
    if (node == nullptr || !node->Supports(request.action)) {
      return false;
    }
    const auto action =
        static_cast<ErrorAction>(request.id - kAccessibleErrorActionBase);
    if (request.action == AccessibleAction::kFocus) {
      error_focus_ = action;
      error_focus_hidden_ = false;
    } else {
      RunErrorAction(action);
    }
    return true;
  }
  if (request.id == kAccessibleStatisticsCopyId && tree != nullptr) {
    const AccessibleNode* node = tree->Find(request.id);
    if (node == nullptr || !node->Supports(request.action) ||
        !layout_.statistics_panel.has_value()) {
      return false;
    }
    CopyStatistics();
    return true;
  }
  std::optional<umbra::ui::Intent> intent = accessibility_->Resolve(request);
  if (!intent.has_value()) {
    return false;
  }
  driver_.Dispatch(umbra::ui::Input{*std::move(intent)});
  return true;
}

void DesktopUi::ReportInputKind(const SDL_Event& event) {
  using umbra::ui::InputKind;
  const auto pointer = [](SDL_MouseID device) {
    return device == SDL_TOUCH_MOUSEID ? InputKind::kTouch
                                       : InputKind::kPointer;
  };
  std::optional<InputKind> kind;
  switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
      if (translator_.TouchWheelActive()) break;
      kind = pointer(event.motion.which);
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      kind = pointer(event.button.which);
      break;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
      kind = InputKind::kTouch;
      break;
    case SDL_EVENT_KEY_DOWN:
      kind = driver_.Config().layout == umbra::ui::Layout::kTv
                 ? InputKind::kRemote
                 : InputKind::kPointer;
      break;
    default:
      break;
  }
  if (kind == InputKind::kTouch && layout_.menu.has_value() &&
      event.type != SDL_EVENT_FINGER_UP &&
      event.type != SDL_EVENT_MOUSE_BUTTON_UP) {
    return;
  }
  if (kind.has_value() && kind != driver_.State().input) {
    driver_.Dispatch(umbra::ui::Intent{umbra::ui::UseInput{.kind = *kind}});
  }
}

bool DesktopUi::TrackWindowFocus(const SDL_Event& event) {
  const bool gained = event.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
  if (!gained && event.type != SDL_EVENT_WINDOW_FOCUS_LOST) {
    return false;
  }
  window_focused_ = gained;
  return true;
}

void DesktopUi::PreparePointerEvent(const SDL_Event& event, std::int64_t now_us,
                                    bool volume_was_open) {
  if (translator_.ExpireVolume(now_us)) {
    ApplyInputDensity();
    if (snapshot_ != nullptr) {
      UpdateLayout(layout_.viewport);
    }
  }
  if (translator_.SelectMouseForMotion(event)) {
    const bool density_changed = ApplyInputDensity();
    if (snapshot_ != nullptr && (density_changed || volume_was_open)) {
      UpdateLayout(layout_.viewport);
    }
  }
}

bool DesktopUi::HandleEvent(const SDL_Event& event,
                            std::span<const std::string> seek_devices,
                            bool seek_scroll_allowed,
                            bool volume_scroll_allowed) {
  const Rect viewport{0, 0, layout_.viewport.width, layout_.viewport.height};
  cursor_.HandleEvent(event, PointerInside(event, viewport));
  const bool focus_changed = TrackWindowFocus(event);
  ReportInputKind(event);
  if (layout_.error.has_value()) {
    HandleErrorBoundary(event);
    HandleErrorInput(event, *layout_.error);
    return true;
  }
  if (TakenByStatistics(event)) {
    return true;
  }
  const bool chrome_visible =
      snapshot_ != nullptr && snapshot_->modes.chrome_visible;
  const bool fullscreen =
      std::holds_alternative<umbra::ui::presentation::Fullscreen>(
          driver_.State().presentation);
  if (std::holds_alternative<umbra::ui::ad::Break>(driver_.State().ad)) {
    seek_devices = {};
  }
  const bool volume_was_open = translator_.VolumeOpen();
  const auto now_us = driver_.NowMicros();
  PreparePointerEvent(event, now_us, volume_was_open);
  ExpireScroll();
  if (event.type == SDL_EVENT_FINGER_UP) {
    AlignTouchSeek();
  }
  const bool was_using_touch = translator_.UsingTouch();
  const auto* focused =
      std::get_if<umbra::ui::focus::On>(&driver_.State().focus);
  const bool volume_focused =
      focused != nullptr && focused->target == umbra::ui::ControlId::kVolume &&
      !umbra::ui::MenuIsOpen(driver_.State());
  if (event.type == SDL_EVENT_KEY_DOWN && volume_focused &&
      layout_.volume_available &&
      layout_.Find(umbra::ui::ControlId::kVolume) == nullptr) {
    translator_.SelectKeyboard();
    UpdateLayout(layout_.viewport);
  }
  double seek_fraction = 0;
  if (event.type == SDL_EVENT_MOUSE_WHEEL && snapshot_ != nullptr) {
    const auto& seek = snapshot_->seek_bar;
    seek_fraction = PlayheadFraction(seek, ExtrapolatedPosition(seek, now_us));
  }
  std::vector<umbra::ui::Input> inputs = translator_.Translate(
      event, layout_, chrome_visible, fullscreen, seek_devices,
      seek_scroll_allowed, volume_focused, now_us, SettingsFocused(),
      volume_scroll_allowed, driver_.State().media.volume, seek_fraction);
  if (event.type == SDL_EVENT_MOUSE_WHEEL) {
    scroll_time_us_ = driver_.NowMicros();
  }
  const bool using_touch = translator_.UsingTouch();
  const bool update_density =
      using_touch ? !translator_.VolumeOpen() &&
                        (event.type == SDL_EVENT_FINGER_UP || volume_was_open ||
                         (!was_using_touch && translator_.Dragging()))
                  : was_using_touch;
  const bool density_changed = update_density && ApplyInputDensity();
  const bool volume_dismissed = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                                translator_.DismissingVolume();
  if (snapshot_ != nullptr &&
      (focus_changed || density_changed || volume_dismissed ||
       translator_.VolumeOpen() != volume_was_open)) {
    UpdateLayout(layout_.viewport);
  }
  const bool handled = volume_dismissed || !inputs.empty();
  const bool volume_key = ChangesVolume(event, driver_.State(), inputs);
  for (umbra::ui::Input& input : inputs) {
    DispatchPastHiddenVolume(std::move(input));
  }
  RevealVolume(volume_key, now_us);
  return handled;
}

bool DesktopUi::HandleTouchWheel(const TouchWheel& wheel) {
  const auto now_us = driver_.NowMicros();
  if (wheel.lift || wheel.momentum) {
    AlignTouchSeek();
  }
  ExpireScroll();
  const bool chrome_visible =
      snapshot_ != nullptr && snapshot_->modes.chrome_visible;
  const auto target =
      translator_.TouchWheelTarget(wheel, layout_, chrome_visible);
  if (target && !translator_.TouchWheelActive()) {
    translator_.SelectTouch();
    driver_.Dispatch(umbra::ui::Intent{
        umbra::ui::UseInput{.kind = umbra::ui::InputKind::kTouch}});
    if (ApplyInputDensity() && snapshot_ != nullptr) {
      UpdateLayout(layout_.viewport);
    }
  }
  std::vector<umbra::ui::Input> inputs;
  const bool volume_was_open = translator_.VolumeOpen();
  const auto& media = driver_.State().media;
  const bool handled = translator_.TranslateTouchWheel(
      wheel, layout_, target, now_us, media.muted ? 0 : media.volume, inputs);
  if (handled) {
    scroll_time_us_ = now_us;
  }
  if (snapshot_ != nullptr && translator_.VolumeOpen() != volume_was_open) {
    UpdateLayout(layout_.viewport);
  }
  for (umbra::ui::Input& input : inputs) {
    DispatchPastHiddenVolume(std::move(input));
  }
  return handled;
}

void DesktopUi::DispatchPastHiddenVolume(umbra::ui::Input input) {
  const auto* keyboard = std::get_if<umbra::ui::KeyboardInput>(&input);
  const bool steps =
      keyboard != nullptr &&
      (std::holds_alternative<umbra::ui::FocusTraverse>(keyboard->intent) ||
       std::holds_alternative<umbra::ui::MoveFocus>(keyboard->intent));
  if (!steps) {
    driver_.Dispatch(std::move(input));
    return;
  }
  driver_.Dispatch(input);
  const auto* focused =
      std::get_if<umbra::ui::focus::On>(&driver_.State().focus);
  if (!layout_.volume_available && focused != nullptr &&
      focused->target == umbra::ui::ControlId::kVolume) {
    driver_.Dispatch(std::move(input));
  }
}

void DesktopUi::HandleErrorBoundary(const SDL_Event& event) {
  if (event.type != SDL_EVENT_WINDOW_MOUSE_LEAVE &&
      event.type != SDL_EVENT_WINDOW_MOUSE_ENTER) {
    return;
  }
  for (umbra::ui::Input& input :
       translator_.Translate(event, layout_, false, false, {}, false, false,
                             driver_.NowMicros())) {
    driver_.Dispatch(std::move(input));
  }
}

void DesktopUi::RevealVolume(bool volume_key, std::int64_t now_us) {
  if (!volume_key) {
    return;
  }
  translator_.RevealVolume(now_us);
  if (snapshot_ != nullptr && snapshot_->modes.chrome_visible) {
    UpdateLayout(layout_.viewport);
  }
}

void DesktopUi::HandleErrorInput(const SDL_Event& event,
                                 const ErrorLayout& error) {
  const auto scroll = [&](float delta) {
    if (!error.details || !error.details->scroll_area) {
      return;
    }
    error_details_scroll_ = std::clamp(error.details->scroll + delta, 0.0F,
                                       error.details->scroll_limit);
    UpdateLayout(layout_.viewport);
  };
  const auto hit =
      [&buttons = error.buttons](Point point) -> std::optional<ErrorAction> {
    const auto found =
        std::ranges::find_if(buttons, [point](const ErrorButton& button) {
          return button.hit.Contains(point);
        });
    return found == buttons.end() ? std::nullopt : std::optional(found->action);
  };
  switch (event.type) {
    case SDL_EVENT_MOUSE_WHEEL:
      scroll(-event.wheel.y * 10);
      return;
    case SDL_EVENT_MOUSE_MOTION:
      if (error_touch_scroll_ && event.motion.which == SDL_TOUCH_MOUSEID &&
          event.motion.yrel != 0) {
        error_press_.reset();
        scroll(-event.motion.yrel);
        return;
      }
      error_hover_ = hit({event.motion.x, event.motion.y});
      return;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      if (event.button.button == SDL_BUTTON_LEFT) {
        error_focus_hidden_ = true;
        error_press_ = hit({event.button.x, event.button.y});
        error_press_device_ = event.button.which;
        error_touch_scroll_ = error_press_device_ == SDL_TOUCH_MOUSEID &&
                              error.details && error.details->scroll_area &&
                              error.details->scroll_area->Contains(
                                  {event.button.x, event.button.y});
      }
      return;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (event.button.button == SDL_BUTTON_LEFT &&
          event.button.which == error_press_device_) {
        error_touch_scroll_ = false;
        const auto pressed = std::exchange(error_press_, std::nullopt);
        if (pressed && pressed == hit({event.button.x, event.button.y})) {
          RunErrorAction(*pressed);
        }
      }
      return;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_FINGER_CANCELED:
      error_press_.reset();
      error_touch_scroll_ = false;
      [[fallthrough]];
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
      error_hover_.reset();
      return;
    case SDL_EVENT_KEY_DOWN: {
      if (event.key.repeat) {
        return;
      }
      const auto key = KeyName(event.key.key, event.key.mod);
      if (key == "Tab" || key == "Shift+Tab") {
        error_focus_hidden_ = false;
        StepErrorFocus(error.buttons, key == "Shift+Tab");
      } else if (driver_.Config().layout == umbra::ui::Layout::kTv &&
                 (key == "ArrowLeft" || key == "ArrowRight" ||
                  key == "ArrowUp" || key == "ArrowDown")) {
        error_focus_hidden_ = false;
        const bool horizontal = key == "ArrowLeft" || key == "ArrowRight";
        const bool reverse = (key == "ArrowLeft" || key == "ArrowUp") !=
                             (horizontal && error.rtl);
        const auto focused = std::ranges::find_if(
            error.buttons, [this](const ErrorButton& button) {
              return button.action == error_focus_;
            });
        if (focused == error.buttons.end()) {
          StepErrorFocus(error.buttons, false);
        } else if (reverse ? focused != error.buttons.begin()
                           : focused + 1 != error.buttons.end()) {
          StepErrorFocus(error.buttons, reverse);
        }
      } else if (key == "Escape") {
        RunErrorAction(error.details && error.details->open
                           ? ErrorAction::kDetails
                           : ErrorAction::kLeaveFullscreen);
      } else if ((key == "Enter" || key == "Space") && error_focus_) {
        RunErrorAction(*error_focus_);
      }
      return;
    }
    default:
      return;
  }
}

void DesktopUi::StepErrorFocus(std::span<const ErrorButton> buttons,
                               bool reverse) {
  if (buttons.empty()) {
    return;
  }
  if (!error_focus_) {
    const auto main =
        std::ranges::find(buttons, ErrorAction::kRetry, &ErrorButton::action);
    if (main != buttons.end()) {
      error_focus_ = main->action;
      return;
    }
  }
  const auto found =
      std::ranges::find_if(buttons, [this](const ErrorButton& button) {
        return button.action == error_focus_;
      });
  if (reverse) {
    error_focus_ = (found == buttons.begin() || found == buttons.end())
                       ? buttons.back().action
                       : (found - 1)->action;
  } else {
    error_focus_ = (found == buttons.end() || found + 1 == buttons.end())
                       ? buttons.front().action
                       : (found + 1)->action;
  }
}

bool DesktopUi::SettingsFocused() const {
  const auto* focused =
      std::get_if<umbra::ui::focus::On>(&driver_.State().focus);
  return focused != nullptr &&
         focused->target == umbra::ui::ControlId::kSettings;
}

bool DesktopUi::TakenByStatistics(const SDL_Event& event) {
  if (!layout_.statistics_panel.has_value() ||
      layout_.statistics_code.has_value() ||
      !HandleStatisticsInput(event, *layout_.statistics_panel)) {
    return false;
  }
  if (snapshot_ != nullptr) {
    UpdateLayout(layout_.viewport);
  }
  return true;
}

void DesktopUi::SetNextVideo(std::optional<NextVideoCard> next) {
  next_video_ = std::move(next);
}

bool DesktopUi::WantsStatistics() const {
  return snapshot_ != nullptr && snapshot_->modes.statistics.has_value() &&
         snapshot_->modes.statistics->panel;
}

void DesktopUi::SetStatistics(StatisticsReadings readings) {
  statistics_readings_ = std::move(readings);
  statistics_readings_us_ = driver_.NowMicros();
}

void DesktopUi::CopyStatistics() {
  constexpr std::int64_t kCopiedMicros = 1'400'000;
  if (!statistics_readings_.has_value()) {
    return;
  }
  const std::string text = StatisticsCopyText(*statistics_readings_, catalogue_,
                                              statistics_last_code_);
  if (CopyText(text)) {
    statistics_copied_until_ = driver_.NowMicros() + kCopiedMicros;
  }
}

bool DesktopUi::CopyText(const std::string& text) const {
  return options_.copy_text ? options_.copy_text(text)
                            : SDL_SetClipboardText(text.c_str());
}

void DesktopUi::ForgetClosedStatistics() {
  if (WantsStatistics()) {
    return;
  }
  statistics_readings_.reset();
  statistics_reading_.reset();
  statistics_press_.reset();
  statistics_touch_y_.reset();
  statistics_scroll_ = 0;
  statistics_copied_until_ = 0;
}

void DesktopUi::DispatchCloseStatistics() {
  driver_.Dispatch(
      umbra::ui::Input{umbra::ui::Intent{umbra::ui::CloseStatistics{}}});
}

bool DesktopUi::PressStatisticsPanel(const SDL_MouseButtonEvent& button,
                                     const StatisticsPanelLayout& panel) {
  if (button.button != SDL_BUTTON_LEFT) {
    return false;
  }
  const Point point{button.x, button.y};
  if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
    if (translator_.Dragging() || !panel.panel.Contains(point)) {
      return false;
    }
    statistics_press_device_ = button.which;
    statistics_press_ = StatisticsPress::kPanel;
    if (panel.close.hit.Contains(point)) {
      statistics_press_ = StatisticsPress::kClose;
    } else if (panel.copy.has_value() && panel.copy->hit.Contains(point)) {
      statistics_press_ = StatisticsPress::kCopy;
    }
    if (button.which == SDL_TOUCH_MOUSEID &&
        panel.content_height > panel.panel.height) {
      statistics_touch_y_ = point.y;
    }
    if (panel.graphs.has_value() && panel.graphs->area.Contains(point)) {
      statistics_reading_ = StatisticsReadingAt(
          (point.x - panel.graphs->area.x) / panel.graphs->area.width);
    }
    return true;
  }
  if (button.which != statistics_press_device_) {
    return false;
  }
  const auto pressed = std::exchange(statistics_press_, std::nullopt);
  if (!pressed.has_value()) {
    return false;
  }
  if (button.which == SDL_TOUCH_MOUSEID) {
    statistics_reading_.reset();
    statistics_touch_y_.reset();
  }
  if (pressed == StatisticsPress::kClose && panel.close.hit.Contains(point)) {
    DispatchCloseStatistics();
  } else if (pressed == StatisticsPress::kCopy && panel.copy.has_value() &&
             panel.copy->hit.Contains(point)) {
    CopyStatistics();
  }
  return true;
}

bool DesktopUi::HandleStatisticsInput(const SDL_Event& event,
                                      const StatisticsPanelLayout& panel) {
  switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION: {
      if (translator_.Dragging()) {
        return false;
      }
      const Point point{event.motion.x, event.motion.y};
      if (event.motion.which == SDL_TOUCH_MOUSEID && statistics_touch_y_) {
        const float delta = point.y - *statistics_touch_y_;
        if (statistics_press_ == StatisticsPress::kPanel ||
            std::abs(delta) >= 6) {
          statistics_press_ = StatisticsPress::kPanel;
          statistics_touch_y_ = point.y;
          statistics_scroll_ = std::clamp(
              panel.scroll - delta, 0.0F,
              std::max(0.0F, panel.content_height - panel.panel.height));
          statistics_reading_.reset();
          return true;
        }
      }
      if (panel.graphs.has_value() && panel.graphs->area.Contains(point)) {
        statistics_reading_ = StatisticsReadingAt(
            (point.x - panel.graphs->area.x) / panel.graphs->area.width);
      } else {
        statistics_reading_.reset();
      }
      return panel.small;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
      return PressStatisticsPanel(event.button, panel);
    case SDL_EVENT_MOUSE_WHEEL:
      if (!panel.panel.Contains({event.wheel.mouse_x, event.wheel.mouse_y})) {
        return false;
      }
      statistics_scroll_ = std::max(0.0F, panel.scroll - (event.wheel.y * 10));
      return true;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_FINGER_CANCELED:
      statistics_reading_.reset();
      statistics_press_.reset();
      statistics_touch_y_.reset();
      return false;
    case SDL_EVENT_KEY_DOWN:
      if (event.key.key == SDLK_C && !event.key.repeat &&
          (event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0) {
        CopyStatistics();
        return true;
      }
      return false;
    default:
      return false;
  }
}

void DesktopUi::RememberStatisticsCode() {
  const umbra::ui::ModesSection& modes = snapshot_->modes;
  if (modes.error.has_value()) {
    statistics_last_code_ = static_cast<int>(modes.error->code);
  } else if (modes.warning.has_value()) {
    statistics_last_code_ = static_cast<int>(modes.warning->code);
  } else if (modes.notice.has_value() &&
             modes.notice->kind == umbra::ui::NoticeKind::kWarning) {
    statistics_last_code_ = static_cast<int>(modes.notice->code);
  }
}

bool DesktopUi::StatisticsMoving() const {
  const auto& statistics = snapshot_->modes.statistics;
  if (!statistics.has_value()) {
    return false;
  }
  return statistics->holding || statistics->code.has_value() ||
         driver_.NowMicros() < statistics_copied_until_ || statistics->panel;
}

void DesktopUi::RunErrorAction(ErrorAction action) {
  const auto& state = driver_.State();
  const auto* failure =
      std::get_if<umbra::ui::playback::Error>(&state.playback);
  if (failure == nullptr || !layout_.error.has_value() ||
      std::holds_alternative<umbra::ui::ad::Break>(state.ad) ||
      snapshot_ == nullptr || !snapshot_->modes.error ||
      snapshot_->modes.error->code != failure->code) {
    return;
  }
  switch (action) {
    case ErrorAction::kRetry:
      if (snapshot_->modes.error->retryable && options_.retry_playback) {
        const auto retry = options_.retry_playback;
        retry();
      }
      return;
    case ErrorAction::kCopy:
      if (CopyText(layout_.error->copy_text)) {
        constexpr std::int64_t kCopiedMicros = 1'400'000;
        error_copied_until_ = driver_.NowMicros() + kCopiedMicros;
      }
      return;
    case ErrorAction::kDetails:
    case ErrorAction::kBack:
      error_details_scroll_ = 0;
      driver_.Dispatch(
          umbra::ui::Input{umbra::ui::Intent{umbra::ui::ToggleErrorDetails{}}});
      return;
    case ErrorAction::kLeaveFullscreen:
      if (std::holds_alternative<umbra::ui::presentation::Fullscreen>(
              state.presentation)) {
        driver_.Dispatch(
            umbra::ui::Input{umbra::ui::Intent{umbra::ui::ToggleFullscreen{}}});
      }
      return;
  }
}

bool DesktopUi::ApplyInputDensity() {
  umbra::theme::Contexts contexts = options_.contexts;
  const std::string_view density =
      translator_.UsingTouch() ? "tablet" : "desktop";
  if (contexts.density == density) {
    return false;
  }
  contexts.density = density;
  return SetTheme(options_.theme, contexts).ok();
}

void DesktopUi::ExpireScroll() {
  const auto now_us = driver_.NowMicros();
  if ((!translator_.Scrolling() && !translator_.TouchWheelActive()) ||
      now_us - scroll_time_us_ < kScrollIdleMicros) {
    return;
  }
  std::vector<umbra::ui::Input> inputs;
  translator_.EndScroll(inputs, now_us);
  for (umbra::ui::Input& input : inputs) {
    driver_.Dispatch(std::move(input));
  }
}

void DesktopUi::ReportAdVolume(const PresentationGeometry& geometry) {
  const auto& [pixels, video, density] = geometry;
  if (!std::isfinite(density) || density <= 0 || pixels.width <= 0) {
    return;
  }
  const umbra::ui::Layout layout = driver_.Config().layout;
  const bool fits = ShowsAdVolume(
      Size{static_cast<float>(pixels.width) / density,
           static_cast<float>(pixels.height) / density},
      translator_.UsingTouch() || layout == umbra::ui::Layout::kMobile,
      layout == umbra::ui::Layout::kTv);
  if (fits != driver_.State().ad_volume_fits) {
    driver_.Dispatch(
        umbra::ui::Intent{umbra::ui::ReportAdVolume{.fits = fits}});
  }
}

bool DesktopUi::Frame(std::int64_t now_us) {
  ExpireScroll();
  if (translator_.ExpireVolume(now_us)) {
    ApplyInputDensity();
  }
  const PresentationGeometry geometry = Geometry();
  if (std::optional<umbra::ui::UiConfig> fitted =
          FittedConfig(driver_.Config(),
                       Size{static_cast<float>(geometry.target.width),
                            static_cast<float>(geometry.target.height)},
                       geometry.density)) {
    driver_.SetConfig(*std::move(fitted));
  }
  ReportAdVolume(geometry);
  std::shared_ptr<const umbra::ui::ViewModel> taken = driver_.TakeSnapshot();
  if (taken != nullptr) {
    const bool opens_error =
        taken->modes.error.has_value() && !taken->modes.ad_active &&
        (snapshot_ == nullptr || !snapshot_->modes.error.has_value() ||
         snapshot_->modes.ad_active);
    if (snapshot_ == nullptr || snapshot_->modes.error != taken->modes.error ||
        taken->modes.ad_active) {
      if (snapshot_ == nullptr || taken->modes.ad_active ||
          !SameError(snapshot_->modes.error, taken->modes.error)) {
        error_focus_.reset();
        error_focus_hidden_ = false;
        error_details_motion_ = {};
      }
      error_hover_.reset();
      error_press_.reset();
      error_copied_until_ = 0;
    }
    snapshot_ = std::move(taken);
    RememberStatisticsCode();
    ForgetClosedStatistics();
    if (opens_error) {
      std::vector<umbra::ui::Input> inputs;
      translator_.CancelInteraction(inputs);
      for (umbra::ui::Input& input : inputs) {
        driver_.Dispatch(std::move(input));
      }
    }
  }
  frame_time_us_ = now_us;
  if (snapshot_ != nullptr) {
    cursor_.Frame(snapshot_->modes.chrome_visible,
                  snapshot_->modes.notice.has_value() ||
                      snapshot_->modes.warning.has_value() ||
                      snapshot_->modes.error.has_value() ||
                      snapshot_->modes.reconnecting.has_value());
    animator_.Update(*snapshot_, now_us);
    UpdateUpNextClock(now_us);
  }
  if (snapshot_ == nullptr || !ComposeFrame(geometry)) {
    return false;
  }
  if (accessibility_ != nullptr) {
    accessibility_->Publish(*snapshot_, layout_, catalogue_);
  }
  const umbra::ui::SeekBarSection& seek = snapshot_->seek_bar;
  animating_ =
      caption_motions_->active || snapshot_->modes.spinner ||
      !fade_.Settled() || !notice_fade_.Settled() || error_arriving_ ||
      error_details_motion_.Active(now_us) || animator_.Active(now_us) ||
      ad_motion_.Active(now_us) || menu_motion_.Active(now_us) ||
      skip_motion_.Active(now_us) || !volume_fade_.Settled() ||
      !volume_motion_.Settled() || !volume_thicken_.Settled() ||
      translator_.VolumeClosePending() || seek.scrub.has_value() ||
      chrome_motion_.Active() || now_us < error_copied_until_ ||
      EndingMoving() || StatisticsMoving() ||
      ((snapshot_->modes.chrome_visible || snapshot_->progress.visible) &&
       seek.playhead.rate != 0);
  return animating_;
}

void DesktopUi::UpdateUpNextClock(std::int64_t now_us) {
  up_next_clock_.Update(
      snapshot_->modes.up_next_seconds,
      snapshot_->menu.open || snapshot_->seek_bar.scrub.has_value(), now_us);
}

bool DesktopUi::EndingMoving() const {
  return (up_next_clock_.Running() && layout_.up_next.has_value()) ||
         !ending_fade_.Settled();
}

float DesktopUi::EndingEntrance(bool reduced_motion) {
  constexpr CubicBezier kEnterEase{.x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
  const bool shown =
      layout_.up_next.has_value() || layout_.live_ended.has_value();
  if (reduced_motion || !shown) {
    ending_fade_.Snap(shown);
  }
  return ending_fade_.Advance(
      shown, frame_time_us_,
      static_cast<std::int64_t>(kUpNextEnterMs * 1000.0F), kEnterEase);
}

void DesktopUi::FrameNotice(FrameInput& input) {
  constexpr CubicBezier kEnterEase{.x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
  constexpr CubicBezier kLeaveEase{.x1 = 0.4, .y1 = 0, .x2 = 0.9, .y2 = 0.6};
  constexpr float kUsPerMs = 1000.0F;
  const bool noticing = layout_.notice.has_value();
  if (noticing) {
    shown_notice_ = layout_.notice;
  }
  if (input.reduced_motion || snapshot_->modes.error.has_value() ||
      snapshot_->modes.ad_active) {
    notice_fade_.Snap(noticing);
  }
  const float ms = noticing ? kNoticeEnterMs : kNoticeLeaveMs;
  const float alpha = notice_fade_.Advance(
      noticing, frame_time_us_, static_cast<std::int64_t>(ms * kUsPerMs),
      noticing ? kEnterEase : kLeaveEase);
  input.notice_alpha = alpha;
  const bool sliding = noticing && shown_notice_.has_value() &&
                       shown_notice_->full &&
                       shown_notice_->style == CardStyle::kDrawer;
  input.notice_slide = sliding ? (1 - alpha) * kNoticeDrawerEnterOffset : 0.0F;
  input.notice_shift = sliding ? 0.0F
                               : (alpha - 1) * (noticing ? kNoticeEnterOffset
                                                         : kNoticeLeaveOffset);
  if (!noticing && alpha > 0 && shown_notice_.has_value()) {
    input.leaving_notice = &*shown_notice_;
  }
}

void DesktopUi::FrameError(FrameInput& input) {
  constexpr CubicBezier kArriveEase{.x1 = 0.2, .y1 = 0.9, .x2 = 0.25, .y2 = 1};
  constexpr float kUsPerMs = 1000.0F;
  error_arriving_ = false;
  if (!layout_.error.has_value()) {
    error_since_us_.reset();
    return;
  }
  if (!error_since_us_.has_value()) {
    error_since_us_ = frame_time_us_;
  }
  input.error_details_pose =
      error_details_motion_.At(*layout_.error, frame_time_us_);
  if (input.reduced_motion || style_.ErrorCardStyle().empty()) {
    return;
  }
  const auto elapsed_ms =
      static_cast<float>(frame_time_us_ - *error_since_us_) / kUsPerMs;
  input.error_alpha = std::clamp(elapsed_ms / kErrorEnterMs, 0.0F, 1.0F);
  input.error_arrival = EvaluateEasing(
      kArriveEase, std::clamp(elapsed_ms / kErrorArriveMs, 0.0F, 1.0F));
  error_arriving_ = elapsed_ms < kErrorArriveMs;
}

float DesktopUi::ChromeAlpha() {
  const bool visible = snapshot_->modes.chrome_visible;
  if (snapshot_->modes.chrome_waiting_for_tv_input ||
      animator_.Animates(visible ? umbra::ui::AnimationSlot::kControlsShow
                                 : umbra::ui::AnimationSlot::kControlsHide)) {
    fade_.Snap(visible);
  }
  const float alpha = fade_.Advance(visible, frame_time_us_, style_);
  return animator_.Playing(umbra::ui::AnimationSlot::kControlsHide,
                           frame_time_us_)
             ? 1.0F
             : alpha;
}

DesktopUi::PresentationGeometry DesktopUi::Geometry() const {
  return {.target = presenter_.TargetPixels(),
          .video = presenter_.VideoRect(),
          .density = presenter_.PixelDensity()};
}

void DesktopUi::AdvanceVolume(LayoutInput& layout_input) {
  using umbra::ui::ControlId;
  const auto* focused =
      std::get_if<umbra::ui::focus::On>(&driver_.State().focus);
  layout_input.volume_open =
      window_focused_ && snapshot_->modes.chrome_visible &&
      (translator_.VolumeOpen() ||
       (focused != nullptr &&
        (driver_.State().input != umbra::ui::InputKind::kTouch ||
         translator_.GetInteraction().keyboard) &&
        (focused->target == ControlId::kMute ||
         focused->target == ControlId::kVolume)));
  layout_input.volume_pointed =
      translator_.VolumePointed() ||
      (focused != nullptr && focused->target == ControlId::kVolume);
  const bool volume_thick =
      layout_input.volume_pointed || translator_.UsingTouch();
  if (options_.contexts.reduced_motion || !layout_.volume_available ||
      !snapshot_->modes.chrome_visible) {
    volume_fade_.Snap(layout_input.volume_open);
    volume_motion_.Snap(layout_input.volume_open);
    volume_thicken_.Snap(volume_thick);
  }
  layout_input.volume_openness = volume_motion_.Advance(
      layout_input.volume_open, frame_time_us_, kVolumeMotionUs, kVolumeEase);
  layout_input.volume_thickening = volume_thicken_.Advance(
      volume_thick, frame_time_us_, kVolumeThickenUs, kVolumeEase);
  volume_shown_ = layout_input.volume_open;
}

void DesktopUi::UpdateLayout(Size viewport) {
  using umbra::ui::ControlId;
  if (!snapshot_->modes.chrome_visible || snapshot_->menu.open ||
      snapshot_->modes.layout == umbra::ui::Layout::kTv) {
    translator_.CloseVolume();
  }
  LayoutInput layout_input;
  layout_input.viewport = viewport;
  layout_input.view_model = snapshot_.get();
  layout_input.style = &style_;
  layout_input.shaper = shaper_.get();
  layout_input.catalogue = &catalogue_;
  layout_input.error_code_copied = frame_time_us_ < error_copied_until_;
  layout_input.error_details_scroll = error_details_scroll_;
  layout_input.volume_touch = translator_.UsingTouch();
  layout_input.statistics_readings =
      statistics_readings_ ? &*statistics_readings_ : nullptr;
  layout_input.statistics_seconds_back = statistics_reading_;
  layout_input.statistics_last_code = statistics_last_code_;
  layout_input.statistics_scroll = statistics_scroll_;
  layout_input.statistics_copied = frame_time_us_ < statistics_copied_until_;
  layout_input.next_video = next_video_ ? &*next_video_ : nullptr;
  AdvanceVolume(layout_input);
  ad_motion_.Follow(*snapshot_, layout_, viewport, frame_time_us_);
  layout_input.ad_speaker = ad_motion_.HoldsSpeaker();
  layout_input.ad_steps = ad_motion_.HeldSteps();
  Layout next = ComputeLayout(layout_input);
  if (next.compact_ending && !layout_.compact_ending &&
      (translator_.Dragging() || translator_.Scrolling())) {
    std::vector<umbra::ui::Input> cancelled;
    translator_.CancelInteraction(cancelled);
    for (umbra::ui::Input& intent : cancelled) {
      driver_.Dispatch(std::move(intent));
    }
  }
  error_details_motion_.Follow(layout_.error, next.error, viewport,
                               frame_time_us_,
                               options_.contexts.reduced_motion);
  layout_ = std::move(next);
  if (!layout_.error || !layout_.error->details ||
      !layout_.error->details->scroll_area) {
    error_details_scroll_ = 0;
  }
  ad_motion_.Settle(layout_, frame_time_us_, options_.contexts.reduced_motion);
  menu_motion_.Follow(*snapshot_, layout_, frame_time_us_,
                      options_.contexts.reduced_motion);
  if (!layout_.volume_available) {
    translator_.CloseVolume();
  }
  if (layout_.error.has_value()) {
    const auto shown = [&buttons = layout_.error->buttons](ErrorAction action) {
      return std::ranges::any_of(buttons, [action](const auto& button) {
        return button.action == action;
      });
    };
    if (error_focus_ == ErrorAction::kDetails && !shown(*error_focus_) &&
        shown(ErrorAction::kBack)) {
      error_focus_ = ErrorAction::kBack;
    } else if (error_focus_ == ErrorAction::kBack && !shown(*error_focus_) &&
               shown(ErrorAction::kDetails)) {
      error_focus_ = ErrorAction::kDetails;
    }
    if ((error_focus_ && !shown(*error_focus_)) ||
        (!error_focus_ && !error_focus_hidden_ &&
         snapshot_->modes.layout == umbra::ui::Layout::kTv)) {
      StepErrorFocus(layout_.error->buttons, false);
    }
    layout_.error->focus = error_focus_hidden_ ? std::nullopt : error_focus_;
    layout_.error->hover = error_hover_;
  }
  constexpr auto centre = umbra::ui::ControlId::kReplayCentre;
  const bool placed = layout_.Find(centre) != nullptr;
  if (snapshot_->modes.chrome_visible &&
      umbra::ui::FindControl(snapshot_->controls.controls, centre) != nullptr &&
      placed != driver_.State().replay_centre_placed) {
    driver_.Dispatch(umbra::ui::ReplayCentrePlacementChanged{.placed = placed});
    if (auto updated = driver_.TakeSnapshot(); updated != nullptr) {
      snapshot_ = std::move(updated);
    }
  }
}

bool DesktopUi::AlignTouchSeek() {
  const auto* scrub =
      std::get_if<umbra::ui::scrub::Scrubbing>(&driver_.State().scrub);
  if (scrub == nullptr) {
    return false;
  }
  const auto fraction = translator_.TouchSeekFraction(layout_);
  if (!fraction || *fraction == scrub->fraction) {
    return false;
  }
  driver_.Dispatch(
      umbra::ui::Intent{umbra::ui::ScrubMove{.fraction = *fraction}});
  return true;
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
  UpdateLayout(logical);
  if (AlignTouchSeek()) {
    if (auto updated = driver_.TakeSnapshot(); updated != nullptr) {
      snapshot_ = std::move(updated);
    }
  }
  FrameInput input;
  input.view_model = snapshot_.get();
  input.layout = &layout_;
  input.style = &style_;
  input.statistics_readings_us = statistics_readings_us_;
  input.up_next_progress = up_next_clock_.Progress();
  input.ending_alpha = EndingEntrance(input.reduced_motion);
  input.shaper = shaper_.get();
  input.catalogue = &catalogue_;
  input.now_us = frame_time_us_;
  input.interaction = translator_.GetInteraction();
  input.touch_input = translator_.TouchKeepsTrackAwake();
  input.touch_seek_down = translator_.TouchSeekDown();
  input.volume_touch = translator_.UsingTouch();
  input.volume_held = translator_.VolumeDragging();
  input.animator = &animator_;
  input.chrome_motion = &chrome_motion_;
  input.chrome_alpha = ChromeAlpha();
  input.high_contrast = Contexts().high_contrast;
  input.glass_surfaces = glass_surfaces_ && !input.high_contrast;
  input.viewport = logical;
  input.video_rect = Rect{static_cast<float>(video.x) / density,
                          static_cast<float>(video.y) / density,
                          static_cast<float>(video.width) / density,
                          static_cast<float>(video.height) / density};
  input.pixel_density = density;
  input.caption_fonts = caption_fonts_.get();
  input.system_fallback = system_fallback_.get();
  input.caption_motions = caption_motions_.get();
  input.tv_caption_drop = animator_.TvCaptionDrop(frame_time_us_);
  input.reduced_motion = options_.contexts.reduced_motion;
  input.slide_chrome_opacity =
      input.reduced_motion ? 1.0F : slide_chrome_opacity_;
  input.ad_pose = ad_motion_.PoseAt(frame_time_us_, input.reduced_motion);
  input.ad_sound_shapes = &ad_sound_shapes_;
  input.menu_pose = menu_motion_.PoseAt(frame_time_us_);
  skip_motion_.Follow(snapshot_->modes.skip, snapshot_->layout.skip_feedback,
                      frame_time_us_);
  input.skip = skip_motion_.At(frame_time_us_, input.reduced_motion);
  input.skip_shapes = &skip_shapes_;
  FrameNotice(input);
  FrameError(input);
  input.volume_alpha = volume_fade_.Advance(volume_shown_, frame_time_us_,
                                            kVolumeFadeUs, kVolumeEase);
  input.caption_tracks = caption_tracks_;
  input.caption_languages = caption_languages_;
  input.captions = &caption_cues_;
  input.caption_bitmaps = &caption_bitmaps_;
  input.media_time_us = caption_media_time_us_;
  input.caption_preferences = caption_preferences_;
  input.caption_appearance = caption_appearance_;
  input.caption_layout = caption_layout_;
  draw_list_ = Compose(input);
  overlay_->SetDrawList(draw_list_, caption_fonts_);
  return true;
}

}
