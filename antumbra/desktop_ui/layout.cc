#include "lux/desktop_ui/layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/ad_bar.h"
#include "lux/desktop_ui/compact_player.h"
#include "lux/desktop_ui/error_details_layout.h"
#include "lux/desktop_ui/error_style.h"
#include "lux/desktop_ui/generated/icon_ids.h"
#include "lux/desktop_ui/geometry.h"
#include "lux/desktop_ui/icons.h"
#include "lux/desktop_ui/live_ended_style.h"
#include "lux/desktop_ui/loading_ring.h"
#include "lux/desktop_ui/notice_style.h"
#include "lux/desktop_ui/player_widths.h"
#include "lux/desktop_ui/reconnect_layout.h"
#include "lux/desktop_ui/statistics.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/structure.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_blocks.h"
#include "lux/desktop_ui/text_shaper.h"
#include "lux/desktop_ui/up_next.h"
#include "lux/desktop_ui/up_next_style.h"
#include "lux/desktop_ui/volume_slider.h"
#include "umbra/base/error_catalogue.h"
#include "umbra/theme/layout.h"
#include "umbra/theme/replay_defaults.h"
#include "umbra/theme/resolver.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

using umbra::ui::ControlId;
using umbra::ui::ControlKind;
using umbra::ui::ControlView;
using umbra::ui::Slot;
using umbra::ui::ViewportControls;

constexpr std::string_view kSheetStyle = "sheet";
constexpr std::string_view kDrawerStyle = "drawer";
constexpr std::string_view kListStyle = "list";
constexpr float kVolumeSliderTargets = 3;
constexpr float kProgressTargets = 3;
constexpr float kSameRowTolerance = 0.5F;

Rect WithReach(const Rect& box, const ButtonReach& reach) {
  return Rect{box.x - reach.across, box.y - reach.above,
              box.width + (2 * reach.across),
              box.height + reach.above + reach.below};
}

ControlLayout PlaceControl(const ControlView& control, const Rect& hit,
                           const Style& style, bool rtl) {
  ControlLayout placed;
  placed.rtl = rtl;
  placed.id = control.id;
  placed.kind = control.kind;
  placed.hit = hit;
  placed.icon_id = IconFromToken(control.icon_token);
  placed.slider = control.kind == ControlKind::kSlider;
  if (placed.slider) {
    const float inset = style.medium / 2;
    placed.track = Rect{hit.x + inset, hit.Centre().y - (style.tight / 2),
                        hit.width - (2 * inset), style.tight};
    placed.knob_diameter = style.medium;
  } else {
    const float side = style.large;
    placed.icon = Rect{hit.Centre().x - (side / 2), hit.Centre().y - (side / 2),
                       side, side};
  }
  return placed;
}

TextBlock LiveBadgeLabel(const LayoutInput& input) {
  TextBlock label =
      MakeBlock(*input.shaper, *input.catalogue,
                input.catalogue->Resolve("control.live", {}), kLiveBadgeFont);
  for (ShapedGlyph& glyph : label.shaped.glyphs) {
    glyph.x_advance += kLiveBadgeTracking;
  }
  label.shaped.advance +=
      kLiveBadgeTracking * static_cast<float>(label.shaped.glyphs.size());
  return label;
}

bool ShowsLabel(ControlId id, float width) {
  return id == ControlId::kHdr || id == ControlId::kLive ||
         (id == ControlId::kAdLearnMore && width >= kCompactPlayerWidth);
}

float LiveBadgeWidth(const TextBlock& label) {
  return kLiveBadgeStart + kLiveBadgeDot + kLiveBadgeGap +
         (label.shaped.advance * label.font_size) + kLiveBadgeEnd;
}

void PlaceLiveBadge(ControlLayout& control, const LayoutInput& input,
                    const FontMetrics& metrics) {
  TextBlock label = LiveBadgeLabel(input);
  const float width = LiveBadgeWidth(label);
  const Point centre = control.hit.Centre();
  control.badge =
      Rect{centre.x - (width / 2), centre.y - (kLiveBadgeHeight / 2), width,
           kLiveBadgeHeight};
  const Rect& badge = control.badge;
  control.icon =
      Rect{badge.FromStart(kLiveBadgeStart, kLiveBadgeDot, control.rtl),
           centre.y - (kLiveBadgeDot / 2), kLiveBadgeDot, kLiveBadgeDot};
  label.origin = Point{
      badge.FromStart(kLiveBadgeStart + kLiveBadgeDot + kLiveBadgeGap,
                      label.shaped.advance * label.font_size, control.rtl),
      BaselineIn(metrics, label.font_size, badge.y, badge.height)};
  control.label = std::move(label);
}

TextBlock HdrBadgeLabel(const LayoutInput& input, const ControlView& control) {
  TextBlock label =
      MakeBlock(*input.shaper, *input.catalogue,
                input.catalogue->Resolve(control.label_key, {}), kHdrBadgeFont);
  for (ShapedGlyph& glyph : label.shaped.glyphs) {
    glyph.x_advance += kHdrBadgeTracking;
  }
  label.shaped.advance +=
      kHdrBadgeTracking * static_cast<float>(label.shaped.glyphs.size());
  return label;
}

float HdrBadgeWidth(const TextBlock& label) {
  return (label.shaped.advance * label.font_size) +
         (2.0F * (kHdrBadgePaddingX + kLiveBadgeBorder));
}

float ControlWidth(const ControlView& control, const LayoutInput& input,
                   const Style& style) {
  if (control.id == ControlId::kHdr) {
    return HdrBadgeWidth(HdrBadgeLabel(input, control));
  }
  if (control.id == ControlId::kLive) {
    return std::max(style.target, LiveBadgeWidth(LiveBadgeLabel(input)));
  }
  if (ShowsLabel(control.id, input.viewport.width)) {
    const TextBlock block = MakeBlock(
        *input.shaper, *input.catalogue,
        input.catalogue->Resolve(control.label_key, {}), style.font_body);
    return (2 * style.medium) + style.large + style.small +
           (block.shaped.advance * block.font_size);
  }
  return control.kind == ControlKind::kSlider
             ? style.target * kVolumeSliderTargets
             : style.target;
}

ControlLayout PlaceAny(const ControlView& control, const Rect& hit,
                       const LayoutInput& input, const Style& style,
                       const FontMetrics& metrics) {
  const bool rtl = input.view_model->modes.control_bar_rtl;
  ControlLayout placed = PlaceControl(control, hit, style, rtl);
  if (control.id == ControlId::kHdr) {
    TextBlock label = HdrBadgeLabel(input, control);
    const float width = HdrBadgeWidth(label);
    const float height =
        kHdrBadgeFont + (2.0F * (kHdrBadgePaddingY + kLiveBadgeBorder));
    const Point centre = hit.Centre();
    placed.badge =
        Rect{centre.x - (width / 2), centre.y - (height / 2), width, height};
    label.origin =
        Point{hit.Centre().x - (label.shaped.advance * label.font_size / 2),
              BaselineIn(metrics, label.font_size, hit.y, hit.height)};
    placed.label = std::move(label);
    return placed;
  }
  if (control.id == ControlId::kLive) {
    PlaceLiveBadge(placed, input, metrics);
    return placed;
  }
  if (!ShowsLabel(control.id, input.viewport.width)) {
    return placed;
  }
  placed.icon =
      Rect{hit.FromStart(style.medium, style.large, rtl),
           hit.Centre().y - (style.large / 2), style.large, style.large};
  TextBlock label = MakeBlock(*input.shaper, *input.catalogue,
                              input.catalogue->Resolve(control.label_key, {}),
                              style.font_body);
  label.origin =
      Point{hit.FromStart(style.medium + style.large + style.small,
                          label.shaped.advance * label.font_size, rtl),
            BaselineIn(metrics, style.font_body, hit.y, hit.height)};
  placed.label = std::move(label);
  return placed;
}

struct ErrorTextKeys {
  umbra::base::ErrorCode code;
  std::string_view title;
  std::string_view advice;
};

ErrorTextKeys ErrorText(umbra::base::ErrorCode code) {
  using umbra::base::ErrorCode;
  constexpr std::array kKeys{
      ErrorTextKeys{.code = ErrorCode::kNetworkTimeout,
                    .title = "error.code_1001.title",
                    .advice = "error.code_1001.advice"},
      ErrorTextKeys{.code = ErrorCode::kNetworkServerError,
                    .title = "error.code_1010.title",
                    .advice = "error.code_1010.advice"},
      ErrorTextKeys{.code = ErrorCode::kSourceNotFound,
                    .title = "error.code_1006.title",
                    .advice = "error.code_1006.advice"},
      ErrorTextKeys{.code = ErrorCode::kNetworkAccessDenied,
                    .title = "error.code_1002.title",
                    .advice = "error.code_1002.advice"},
      ErrorTextKeys{.code = ErrorCode::kDrmLicenseDenied,
                    .title = "error.code_5001.title",
                    .advice = "error.code_5001.advice"},
      ErrorTextKeys{.code = ErrorCode::kCodecUnsupported,
                    .title = "error.code_4001.title",
                    .advice = "error.code_4001.advice"},
      ErrorTextKeys{.code = ErrorCode::kMediaCorrupt,
                    .title = "error.code_3001.title",
                    .advice = "error.code_3001.advice"},
  };
  for (const ErrorTextKeys& keys : kKeys) {
    if (keys.code == code) {
      return keys;
    }
  }
  return ErrorTextKeys{.code = code,
                       .title = "error.generic.title",
                       .advice = "error.generic.advice"};
}

struct ErrorFrame {
  CardStyle style = CardStyle::kPanel;
  ErrorMetrics size{};
  bool portrait = false;
  bool compact = false;
  bool plain_retry = false;
  float max_width = 0;
  float side = 0;
};

float PlainRetrySize(float width) {
  if (width < kNoticeTinyWidth) {
    return kErrorListTinyRetrySize;
  }
  return width < kNoticeShortWidth ? kErrorListShortRetrySize
                                   : kErrorListRetrySize;
}

ErrorFrame ErrorFrameFor(const LayoutInput& input) {
  const auto [width, height] = input.viewport;
  const std::string_view style = input.style->ErrorCardStyle();
  const bool themed = !style.empty();
  ErrorFrame frame;
  frame.portrait = themed && height > width;
  const float fit = frame.portrait ? std::max(width, kErrorCompactWidth)
                                   : std::min(width, 2 * height);
  frame.size = DefaultErrorMetrics(fit);
  frame.compact = fit < kErrorCompactWidth;
  const CardStyle themed_style = CardStyleOf(style);
  if (themed && !frame.compact) {
    frame.style = themed_style;
  }
  frame.plain_retry = themed_style == CardStyle::kList &&
                      input.view_model->modes.layout != umbra::ui::Layout::kTv;
  if (frame.plain_retry) {
    frame.size.retry_size = PlainRetrySize(fit);
    frame.size.retry_padding_x = 0;
    frame.size.retry_padding_y = kErrorListRetryPadding;
  }
  frame.max_width =
      std::clamp(width - (2 * frame.size.padding), 0.0F, kErrorContentWidth);
  switch (frame.style) {
    case CardStyle::kSheet:
      frame.side = kErrorSheetPaddingInline + kErrorSheetBorderWidth;
      frame.max_width = std::max(0.0F, frame.max_width - (2 * frame.side));
      break;
    case CardStyle::kDrawer:
      frame.side = kErrorDrawerPadding;
      frame.max_width =
          std::max(0.0F, (frame.portrait ? width : kErrorDrawerWidth) -
                             (2 * frame.side));
      break;
    case CardStyle::kList:
      frame.side = frame.portrait ? kErrorListPortraitPaddingInline
                                  : kErrorListPaddingInline;
      frame.max_width =
          std::clamp(width - (2 * frame.side), 0.0F, kErrorListWidth);
      frame.size.title_size = kErrorListTitleSize;
      frame.size.advice_size = kErrorListAdviceSize;
      frame.size.icon_size = 0;
      break;
    case CardStyle::kPanel:
      break;
  }
  return frame;
}

struct ErrorContent {
  TextBlock code;
  std::optional<TextBlock> retry;
  bool message = true;
  float title_line = 0;
  float advice_line = 0;
  float code_height = 0;
  float retry_height = 0;
  float code_width = 0;
  float button_width = 0;
  float widest = 0;
  float height = 0;
};

void WriteErrorText(ErrorLayout& error, const LayoutInput& input,
                    const ErrorFrame& frame, umbra::base::ErrorCode code,
                    bool message) {
  const StringCatalogue& catalogue = *input.catalogue;
  const TextShaper& shaper = *input.shaper;
  const ErrorTextKeys text = ErrorText(code);
  error.code = absl::StrCat("LUX-", static_cast<std::int64_t>(code));
  error.heading = catalogue.Resolve(text.title, {});
  error.advice = catalogue.Resolve(text.advice, {});
  error.title = MakeWrappedBlocks(shaper, catalogue, error.heading,
                                  frame.size.title_size, frame.max_width);
  if (message) {
    const float size = frame.size.advice_size;
    const float advice_width =
        MakeBlock(shaper, catalogue, "0", size).shaped.advance * size *
        kErrorAdviceColumns;
    error.message = MakeWrappedBlocks(shaper, catalogue, error.advice, size,
                                      std::min(frame.max_width, advice_width));
  }
}

ErrorContent MeasureError(ErrorLayout& error, const LayoutInput& input,
                          const ErrorFrame& frame, umbra::base::ErrorCode code,
                          bool retryable) {
  const ErrorMetrics& size = frame.size;
  const StringCatalogue& catalogue = *input.catalogue;
  const TextShaper& shaper = *input.shaper;
  const FontMetrics metrics = shaper.Metrics();
  ErrorContent content;
  content.message = size.icon_size > 0 || frame.style == CardStyle::kList;
  WriteErrorText(error, input, frame, code, content.message);
  content.code =
      MakeBlock(shaper, catalogue,
                input.error_code_copied ? catalogue.Resolve("error.copied", {})
                                        : error.code,
                size.code_size);
  content.title_line = size.title_size * kErrorTitleLeading;
  content.advice_line = LineHeight(metrics, size.advice_size);
  content.code_height = LineHeight(metrics, size.code_size);
  content.code_width = content.code.shaped.advance * size.code_size;
  content.height =
      (content.title_line * static_cast<float>(error.title.size())) + size.gap +
      size.code_margin + content.code_height;
  if (size.icon_size > 0) {
    content.height += size.icon_size + size.gap + 2;
  }
  if (content.message) {
    content.height += size.gap + (content.advice_line *
                                  static_cast<float>(error.message.size()));
  }
  if (retryable) {
    content.retry =
        MakeBlock(shaper, catalogue, catalogue.Resolve("error.retry", {}),
                  size.retry_size);
    content.retry_height =
        LineHeight(metrics, size.retry_size) + (2 * size.retry_padding_y);
    content.button_width = (content.retry->shaped.advance * size.retry_size) +
                           (2 * size.retry_padding_x);
    content.height += size.gap + size.retry_margin + content.retry_height;
  }
  content.widest =
      std::max({size.icon_size, content.code_width, content.button_width});
  for (const std::vector<TextBlock>* lines : {&error.title, &error.message}) {
    for (const TextBlock& line : *lines) {
      content.widest =
          std::max(content.widest, line.shaped.advance * line.font_size);
    }
  }
  return content;
}

float PlaceErrorSurface(ErrorLayout& error, const ErrorFrame& frame,
                        Size viewport, Size content) {
  const auto [width, height] = viewport;
  if (frame.style == CardStyle::kSheet) {
    const float box_width = std::min(width, content.width + (2 * frame.side));
    const float inset = kErrorSheetPaddingBlock + kErrorSheetBorderWidth;
    const float box_height = content.height + (2 * inset);
    error.surface =
        Rect{(width - box_width) / 2, std::max(0.0F, (height - box_height) / 2),
             box_width, box_height};
    error.surface_radius = kErrorSheetRadius;
    return error.surface.y + inset;
  }
  if (frame.style == CardStyle::kDrawer && frame.portrait) {
    const float box_height =
        std::min(height, content.height + (2 * frame.side));
    error.surface = Rect{0, height - box_height, width, box_height};
    error.surface_radius = kErrorDrawerRadius;
    return error.surface.y + frame.side;
  }
  if (frame.style == CardStyle::kDrawer) {
    error.surface = Rect{error.rtl ? 0.0F : width - kErrorDrawerWidth, 0,
                         kErrorDrawerWidth, height};
  }
  return std::max(0.0F, (height - content.height) / 2);
}

float ErrorLineX(const ErrorLayout& error, const ErrorFrame& frame, float width,
                 float item_width) {
  if (frame.style == CardStyle::kDrawer) {
    return error.rtl ? error.surface.Right() - frame.side - item_width
                     : error.surface.x + frame.side;
  }
  if (frame.style == CardStyle::kList) {
    return error.rtl ? frame.side : width - frame.side - item_width;
  }
  return (width - item_width) / 2;
}

float PlaceErrorLines(const ErrorLayout& error, const ErrorFrame& frame,
                      const FontMetrics& metrics, float width,
                      std::vector<TextBlock>& lines, float line_height,
                      float top) {
  for (TextBlock& line : lines) {
    line.origin = Point{
        ErrorLineX(error, frame, width, line.shaped.advance * line.font_size),
        BaselineIn(metrics, line.font_size, top, line_height)};
    top += line_height;
  }
  return top;
}

void PlaceErrorActions(ErrorLayout& error, const ErrorFrame& frame,
                       ErrorContent content, const FontMetrics& metrics,
                       float width, float top) {
  const ErrorMetrics& size = frame.size;
  if (content.retry.has_value()) {
    top += size.gap + size.retry_margin;
    const float left = ErrorLineX(error, frame, width, content.button_width);
    content.retry->origin = {
        left + size.retry_padding_x,
        BaselineIn(metrics, size.retry_size, top, content.retry_height)};
    error.buttons.push_back(ErrorButton{
        .action = ErrorAction::kRetry,
        .hit = Rect{left, top, content.button_width, content.retry_height},
        .text = std::move(content.retry)});
    top += content.retry_height;
  }
  const float code_gap = size.gap + size.code_margin;
  top += code_gap;
  const float left = ErrorLineX(error, frame, width, content.code_width);
  content.code.origin = {
      left, BaselineIn(metrics, size.code_size, top, content.code_height)};
  const float code_top = std::max(top - kErrorCopyInsetY, top - code_gap);
  error.buttons.push_back(ErrorButton{
      .action = ErrorAction::kCopy,
      .hit = Rect{left - kErrorCopyInsetX, code_top,
                  content.code_width + (2 * kErrorCopyInsetX),
                  top + content.code_height + kErrorCopyInsetY - code_top},
      .text = std::move(content.code)});
}

ErrorButton LeaveFullscreenButton(Size viewport) {
  return ErrorButton{
      .action = ErrorAction::kLeaveFullscreen,
      .hit = Rect{std::max(0.0F, viewport.width - kErrorExitRight -
                                     kErrorExitSize - kErrorExitInsetX),
                  std::max(0.0F, viewport.height - kErrorExitBottom -
                                     kErrorExitSize - kErrorExitInsetY),
                  kErrorExitSize + (2 * kErrorExitInsetX),
                  kErrorExitSize + (2 * kErrorExitInsetY)},
      .text = std::nullopt};
}

std::optional<ErrorLayout> PlaceError(const LayoutInput& input) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (!modes.error.has_value()) {
    return std::nullopt;
  }
  const FontMetrics metrics = input.shaper->Metrics();
  const float width = input.viewport.width;
  const ErrorFrame frame = ErrorFrameFor(input);
  const ErrorMetrics& size = frame.size;
  ErrorLayout error;
  error.style = frame.style;
  error.compact = frame.compact;
  error.plain_retry = frame.plain_retry;
  error.rtl = modes.rtl;
  ErrorContent content = MeasureError(error, input, frame, modes.error->code,
                                      modes.error->retryable);
  float top = PlaceErrorSurface(error, frame, input.viewport,
                                Size{content.widest, content.height});
  error.panel =
      frame.style == CardStyle::kSheet || frame.style == CardStyle::kDrawer
          ? error.surface
          : Rect{ErrorLineX(error, frame, width, frame.max_width), top,
                 frame.max_width, content.height};
  if (size.icon_size > 0) {
    error.icon = Rect{ErrorLineX(error, frame, width, size.icon_size), top,
                      size.icon_size, size.icon_size};
    top += size.icon_size + size.gap + 2;
  }
  top = PlaceErrorLines(error, frame, metrics, width, error.title,
                        content.title_line, top);
  if (content.message) {
    top = PlaceErrorLines(error, frame, metrics, width, error.message,
                          content.advice_line, top + size.gap);
  }
  PlaceErrorActions(error, frame, std::move(content), metrics, width, top);
  error.copy_text = error.code;
  if (modes.error->details.has_value() && width >= kNoticeTinyWidth) {
    ArrangeErrorDetails(error, {.layout = &input,
                                .details = &*modes.error->details,
                                .size = size,
                                .style = frame.style,
                                .portrait = frame.portrait,
                                .plain_retry = frame.plain_retry,
                                .side = frame.side,
                                .max_width = frame.max_width});
  }
  if (modes.presentation == umbra::ui::PresentationMode::kFullscreen) {
    error.buttons.push_back(LeaveFullscreenButton(input.viewport));
  }
  return error;
}

bool ShowsAdPosition(const umbra::ui::ModesSection& modes, float width) {
  return modes.ad_show_pod_position && modes.ad_pod_size > 0 &&
         width >= kNarrowPlayerWidth;
}

bool ShowsAdCountdown(const umbra::ui::ModesSection& modes) {
  return modes.ad_show_countdown &&
         modes.ad_skip == umbra::ui::AdSkip::kWaiting &&
         modes.ad_countdown_seconds > 0;
}

void PlaceAdElements(Layout& layout, const LayoutInput& input,
                     const FontMetrics& metrics, const Rect& status,
                     float font_size) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (!modes.ad_active) {
    return;
  }
  const float width = input.viewport.width;
  const float baseline =
      BaselineIn(metrics, font_size, status.y, status.height);
  layout.provider_reserved = Rect{0, 0, width, layout.band.y};
  if (ShowsAdPosition(modes, width)) {
    const std::string text = input.catalogue->Resolve(
        width < kCompactPlayerWidth ? "ad.pod_position_compact"
                                    : "ad.pod_position",
        {umbra::ui::TextArg{
             .name = "index",
             .value = static_cast<std::int64_t>(modes.ad_pod_index)},
         umbra::ui::TextArg{
             .name = "count",
             .value = static_cast<std::int64_t>(modes.ad_pod_size)}});
    TextBlock block =
        MakeBlock(*input.shaper, *input.catalogue, text, font_size);
    block.origin =
        Point{status.FromStart(0, block.shaped.advance * block.font_size,
                               modes.control_bar_rtl),
              baseline};
    layout.ad_position = std::move(block);
  }
  if (ShowsAdCountdown(modes)) {
    const std::string text = input.catalogue->Resolve(
        width < kMinimalPlayerWidth ? "ad.countdown_compact" : "ad.countdown",
        {umbra::ui::TextArg{.name = "seconds",
                            .value = modes.ad_countdown_seconds}});
    TextBlock block =
        MakeBlock(*input.shaper, *input.catalogue, text, font_size);
    const float text_width = block.shaped.advance * font_size;
    block.origin = Point{
        status.FromStart(0, text_width, !modes.control_bar_rtl), baseline};
    layout.ad_countdown = std::move(block);
  }
}

float ThemedSpinnerSide(const LayoutInput& input) {
  const auto size =
      static_cast<float>(input.view_model->layout.spinner_size_px);
  const auto [width, height] = input.viewport;
  const float scale = input.view_model->modes.layout == umbra::ui::Layout::kTv
                          ? kTvControlScale
                          : 1.0F;
  const float across = width / scale;
  if (height > width || across >= kSmallSpinnerWidth) {
    return size * scale;
  }
  return scale * std::min(size, across < kSmallestSpinnerWidth
                                    ? kSmallestSpinner
                                    : kSmallSpinner);
}

std::string NoticeMessage(const LayoutInput& input,
                          const umbra::ui::Notice& notice) {
  const StringCatalogue& catalogue = *input.catalogue;
  if (notice.kind == umbra::ui::NoticeKind::kConnectionLost) {
    return catalogue.Resolve("notice.connection_lost", {});
  }
  if (notice.kind == umbra::ui::NoticeKind::kConnectionRestored) {
    return catalogue.Resolve("notice.connection_restored", {});
  }
  switch (notice.code) {
    case umbra::base::ErrorCode::kLiveBehindWindow:
      return catalogue.Resolve("notice.behind_live", {});
    case umbra::base::ErrorCode::kCapabilityChanged:
      return catalogue.Resolve("notice.hdr_lost", {});
    case umbra::base::ErrorCode::kTextInvalid:
      return catalogue.Resolve("notice.subtitles", {});
    case umbra::base::ErrorCode::kMediaCorrupt: {
      const std::int64_t duration = input.view_model->seek_bar.duration_us;
      return catalogue.Resolve(
          "notice.incomplete",
          {umbra::ui::TextArg{
              .name = "time",
              .value =
                  FormatClock(duration, duration >= kMicrosecondsPerHour)}});
    }
    default:
      return {};
  }
}

struct NoticeBox {
  float font = 0;
  float padding_x = 0;
  float padding_y = 0;
  float radius = 0;
  float inset = 0;
  float inset_y = 0;
};

NoticeBox NoticeBoxFor(float width, bool portrait, bool themed) {
  NoticeBox box{.font = kNoticeFontSize,
                .padding_x = kNoticePaddingInline,
                .padding_y = kNoticePaddingBlock,
                .radius = kNoticeRadius,
                .inset = kNoticeInset};
  if (themed && portrait) {
    box.inset = kNoticePortraitInset;
    return box;
  }
  if (width < kNoticeCompactWidth) {
    box = {.font = kNoticeCompactFontSize,
           .padding_x = kNoticeCompactPaddingInline,
           .padding_y = kNoticeCompactPaddingBlock,
           .radius = kNoticeCompactRadius,
           .inset = kNoticeCompactInset};
  }
  if (width < kNoticeShortWidth) {
    box.font = kNoticeShortFontSize;
  }
  if (width < kNoticeTinyWidth) {
    box.font = kNoticeTinyFontSize;
    box.padding_x = kNoticeTinyPaddingInline;
    box.padding_y = kNoticeTinyPaddingBlock;
  }
  if (portrait) {
    box.inset = kNoticePortraitInset;
  }
  return box;
}

NoticeBox ThemedNoticeBox(float width, bool portrait, bool themed,
                          CardStyle style, bool full) {
  NoticeBox box = NoticeBoxFor(width, portrait, themed);
  box.inset_y = box.inset;
  if (style == CardStyle::kList) {
    box.padding_x = 0;
    if (full) {
      box.font = kNoticeListFontSize;
      box.padding_y = kNoticeListPaddingBlock;
      box.inset = portrait ? kNoticeListPortraitInset : kNoticeListInsetInline;
      box.inset_y = portrait ? kNoticeListPortraitInset : kNoticeListInsetBlock;
    } else {
      if (width >= kNoticeShortWidth) {
        box.font = kNoticeListCompactFontSize;
      }
      box.padding_y = 0;
      box.inset = kNoticeListCompactInsetInline;
      box.inset_y = kNoticeListCompactInsetBlock;
    }
  }
  if (style == CardStyle::kSheet) {
    box.padding_x += kNoticeSheetBorderWidth;
    box.padding_y += kNoticeSheetBorderWidth;
    box.radius = full ? kNoticeSheetRadius : box.radius;
  }
  if (full && !portrait && style == CardStyle::kDrawer) {
    box.inset_y = kNoticeDrawerInset;
  }
  return box;
}

float NoticeLeft(CardStyle style, bool wide, bool rtl, float width,
                 float card_width, float inset) {
  if (wide && style == CardStyle::kSheet) {
    return (width - card_width) / 2;
  }
  if (wide && style == CardStyle::kDrawer) {
    return rtl ? 0.0F : width - card_width;
  }
  return rtl ? width - inset - card_width : inset;
}

Rect NoticeSurfaceOf(const NoticeLayout& notice, bool rtl) {
  Rect surface = notice.card;
  if (notice.full && notice.style == CardStyle::kDrawer) {
    surface.width += notice.radius;
    surface.x -= rtl ? notice.radius : 0.0F;
  }
  return surface;
}

void PlaceNoticeContent(NoticeLayout& notice, const FontMetrics& metrics,
                        const NoticeBox& box, float icon, float close, bool rtl,
                        bool touch, float row_width) {
  const float middle = notice.card.y + (notice.card.height / 2);
  const float leading = icon > 0 ? icon + kNoticeGap : 0.0F;
  if (icon > 0) {
    notice.icon = Rect{notice.card.FromStart(box.padding_x, icon, rtl),
                       middle - (icon / 2), icon, icon};
  }
  const float line_height = box.font * kNoticeLeading;
  float top =
      middle - (line_height * static_cast<float>(notice.lines.size()) / 2);
  for (TextBlock& line : notice.lines) {
    line.origin =
        Point{notice.card.FromStart(box.padding_x + leading,
                                    line.shaped.advance * line.font_size, rtl),
              BaselineIn(metrics, line.font_size, top, line_height)};
    top += line_height;
  }
  if (notice.code) {
    const float code_width =
        notice.code->shaped.advance * notice.code->font_size;
    const float after = close > 0 ? close + kNoticeGap : 0.0F;
    notice.code->origin = Point{
        notice.card.FromStart(row_width - box.padding_x - after - code_width,
                              code_width, rtl),
        BaselineIn(metrics, notice.code->font_size, middle - (line_height / 2),
                   line_height)};
  }
  if (close > 0) {
    notice.close = Rect{
        notice.card.FromStart(row_width - box.padding_x - close, close, rtl),
        middle - (close / 2), close, close};
    notice.close_hit =
        touch ? notice.close.Inflated(kNoticeCloseHitInset) : notice.close;
  }
}

std::optional<NoticeLayout> PlaceNotice(const LayoutInput& input) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (!modes.notice.has_value()) {
    return std::nullopt;
  }
  NoticeLayout notice;
  notice.message = NoticeMessage(input, *modes.notice);
  if (notice.message.empty()) {
    return std::nullopt;
  }
  const float width = input.viewport.width;
  const bool compact = width < kNoticeCompactWidth;
  const std::string_view style = input.style->NoticeCardStyle();
  const bool themed = !style.empty();
  const bool portrait = input.viewport.height > width &&
                        (themed || modes.layout == umbra::ui::Layout::kMobile);
  notice.style = CardStyleOf(style);
  notice.full = themed && (portrait || !compact);
  const bool wide = notice.full && !portrait;
  const NoticeBox box =
      ThemedNoticeBox(width, portrait, themed, notice.style, notice.full);
  notice.radius = box.radius;
  const bool iconless =
      width < kNoticeTinyWidth || notice.style == CardStyle::kList ||
      (modes.compact_messages && IsNarrowLandscape(input.viewport));
  const float icon = iconless ? 0.0F : kNoticeIconSize;
  const bool room_for_details = width >= kNoticeShortWidth ||
                                (portrait && notice.style == CardStyle::kList);
  const bool closable =
      room_for_details && modes.layout != umbra::ui::Layout::kTv;
  const float close = closable ? kNoticeCloseSize : 0.0F;
  const bool docked = wide && notice.style == CardStyle::kDrawer;
  const bool stretched = portrait || (compact && !docked);
  const float available = std::max(0.0F, width - (2 * box.inset));
  const float limit =
      stretched ? available : std::min(kNoticeMaxWidth, available);
  if (input.style->detailed && room_for_details &&
      modes.notice->kind == umbra::ui::NoticeKind::kWarning) {
    notice.code = MakeBlock(
        *input.shaper, *input.catalogue,
        absl::StrCat("LUX-", static_cast<std::int64_t>(modes.notice->code)),
        kNoticeCodeFontSize);
  }
  const float code_width =
      notice.code ? notice.code->shaped.advance * notice.code->font_size : 0.0F;
  const float around = (2 * box.padding_x) +
                       (icon > 0 ? icon + kNoticeGap : 0.0F) +
                       (notice.code ? code_width + kNoticeGap : 0.0F) +
                       (closable ? close + kNoticeGap : 0.0F);
  notice.lines =
      MakeWrappedBlocks(*input.shaper, *input.catalogue, notice.message,
                        box.font, std::max(0.0F, limit - around));
  float advance = 0;
  for (const TextBlock& line : notice.lines) {
    advance = std::max(advance, line.shaped.advance * line.font_size);
  }
  const float text_height =
      box.font * kNoticeLeading * static_cast<float>(notice.lines.size());
  const float inner = std::max({text_height, icon, close});
  const float content_width = std::min(limit, around + advance);
  const float card_width = stretched ? limit : content_width;
  notice.card = Rect{
      NoticeLeft(notice.style, wide, modes.rtl, width, card_width, box.inset),
      box.inset_y, card_width, inner + (2 * box.padding_y)};
  notice.surface = NoticeSurfaceOf(notice, modes.rtl);
  const float row_width =
      notice.style == CardStyle::kList && notice.lines.size() == 1
          ? content_width
          : card_width;
  PlaceNoticeContent(notice, input.shaper->Metrics(), box, icon, close,
                     modes.rtl, input.volume_touch, row_width);
  return notice;
}

const umbra::theme::ReplaySize& ReplaySizeFor(float width) {
  for (const umbra::theme::ReplaySize& size :
       umbra::theme::kNarrowReplaySizes) {
    if (width < size.below_width) {
      return size;
    }
  }
  return umbra::theme::kDefaultReplaySize;
}

float LiveEndedTop(Size viewport, bool under_replay, bool upright) {
  const float height = viewport.height;
  const float width = upright
                          ? std::max(viewport.width, float{kCompactPlayerWidth})
                          : viewport.width;
  const float centre =
      height * (upright ? kUpNextUprightReplayCentre
                        : ReplaySizeFor(width).centre_fraction);
  if (width < kSmallPlayerWidth) {
    if (under_replay) {
      return centre + kLiveEndedSmallOffset;
    }
    return (height / 2) - (width < kMinimalPlayerWidth
                               ? kLiveEndedMinimalAloneRise
                               : kLiveEndedSmallAloneRise);
  }
  if (width < kCompactPlayerWidth) {
    return centre + kLiveEndedCompactOffset;
  }
  return under_replay ? centre + kLiveEndedOffset
                      : (height / 2) - kLiveEndedAloneRise;
}

void DropEmptyBar(Layout& layout) {
  if (layout.live_ended.has_value() && layout.controls.empty()) {
    layout.surfaces.clear();
  }
}

std::optional<LiveEndedLayout> PlaceLiveEnded(const Layout& layout,
                                              const LayoutInput& input) {
  if (!input.view_model->modes.live_ended || layout.error.has_value()) {
    return std::nullopt;
  }
  const float width = input.viewport.width;
  float font = kLiveEndedFontSize;
  if (width < kMinimalPlayerWidth) {
    font = kLiveEndedMinimalFontSize;
  } else if (width < kSmallPlayerWidth && !ThemedUpright(input)) {
    font = kLiveEndedSmallFontSize;
  }
  const float line_height = font * kLiveEndedLeading;
  const float first = LiveEndedTop(
      input.viewport, layout.Find(ControlId::kReplayCentre) != nullptr,
      ThemedUpright(input));
  float inset = kLiveEndedInset;
  const ControlLayout* way_out = layout.Find(ControlId::kFullscreen);
  if (width < kMinimalPlayerWidth && way_out != nullptr &&
      way_out->hit.Bottom() > first) {
    inset =
        std::max(inset, std::min(way_out->hit.Right(), width - way_out->hit.x));
  }
  const float available = std::max(0.0F, width - (2 * inset));
  LiveEndedLayout ended;
  ended.message = input.catalogue->Resolve("notice.live_ended", {});
  ended.lines = MakeWrappedBlocks(*input.shaper, *input.catalogue,
                                  ended.message, font, available);
  const FontMetrics metrics = input.shaper->Metrics();
  float top = first;
  for (TextBlock& line : ended.lines) {
    line.origin = Point{(width - (line.shaped.advance * line.font_size)) / 2,
                        BaselineIn(metrics, line.font_size, top, line_height)};
    top += line_height;
  }
  ended.box = Rect{inset, first, available, top - first};
  return ended;
}

void PlaceContentElements(Layout& layout, const LayoutInput& input,
                          const Style& style) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (modes.ad_active) {
    return;
  }
  layout.error = PlaceError(input);
  layout.notice = PlaceNotice(input);
  layout.live_ended = PlaceLiveEnded(layout, input);
  DropEmptyBar(layout);
  if (modes.spinner) {
    SpinnerLayout spinner;
    spinner.centre = Point{input.viewport.width / 2, input.viewport.height / 2};
    if (const std::optional<RingPlacement> ring = ThemedLoadingRing(
            input, layout.viewport_controls ==
                       umbra::ui::ViewportControls::kUpright)) {
      layout.spinner = RingSpinner(*ring);
      return;
    }
    spinner.side = ThemedSpinnerSide(input);
    spinner.themed = spinner.side > 0;
    if (!spinner.themed) {
      spinner.side = style.target;
    }
    spinner.radius = spinner.side / 2;
    spinner.dot = style.small;
    layout.spinner = spinner;
  }
}

void ReserveDigits(std::string& text) {
  for (char& character : text) {
    if (character >= '0' && character <= '9') {
      character = '0';
    }
  }
}

std::string ElapsedOnlyText(bool primary, std::int64_t position_us,
                            std::int64_t duration, bool with_hours,
                            bool reserve) {
  if (!primary) {
    return {};
  }
  std::string text = FormatClock(reserve ? duration : position_us, with_hours);
  if (reserve) {
    ReserveDigits(text);
  }
  return text;
}

std::string LiveClockText(const umbra::ui::SeekBarSection& seek_bar,
                          std::int64_t position_us,
                          const StringCatalogue& catalogue, bool reserve) {
  if (!reserve && !seek_bar.live_offset_us.has_value()) {
    return {};
  }
  const bool elapsed =
      seek_bar.at_live_edge && seek_bar.live_offset_us.has_value();
  std::int64_t clock_us = 0;
  if (reserve) {
    clock_us = seek_bar.window_end_us - seek_bar.window_start_us;
  } else if (elapsed) {
    clock_us = *seek_bar.live_offset_us;
  } else {
    clock_us = std::max<std::int64_t>(seek_bar.window_end_us - position_us, 0);
  }
  const auto rounded_us =
      std::min(clock_us, std::numeric_limits<std::int64_t>::max() -
                             kLiveClockRoundingUs) +
      kLiveClockRoundingUs;
  std::string text = FormatClock(rounded_us, false);
  if (reserve) {
    ReserveDigits(text);
  }
  if (elapsed) {
    return text;
  }
  return catalogue.Resolve(
      "time.behind_live",
      {umbra::ui::TextArg{.name = "clock", .value = std::move(text)}});
}

enum class ElementKind { kControl, kSeek, kTime, kSpace };

struct Element {
  ElementKind kind = ElementKind::kSpace;
  const ControlView* control = nullptr;
  TimeSide side = TimeSide::kPrimary;
  float width = 0;
  float separator_width = 0;
  float after = 0;
};

struct RowPlan {
  bool styled = false;
  std::vector<Element> start;
  std::optional<Element> flex;
  std::vector<Element> end;
  bool split = false;
  bool ad_status = false;
};

struct RegionPlan {
  std::vector<RowPlan> rows;
  std::string surface;
  bool styled = false;
};

bool IsButton(const Element& element) {
  return element.kind == ElementKind::kControl;
}

std::string_view SeparatorMark(umbra::ui::TimeSeparator separator) {
  switch (separator) {
    case umbra::ui::TimeSeparator::kSlash:
      return "/";
    case umbra::ui::TimeSeparator::kBar:
      return "|";
    case umbra::ui::TimeSeparator::kDot:
      return "\u00b7";
  }
  return "/";
}

bool HoldsContent(const umbra::ui::LayoutRowView& row) {
  return std::ranges::any_of(row.items, [](const auto& item) {
    return item.kind != umbra::theme::LayoutItemKind::kSpacer &&
           item.kind != umbra::theme::LayoutItemKind::kTitle;
  });
}

umbra::ui::LayoutItemView Item(umbra::theme::LayoutItemKind kind, bool grow) {
  return umbra::ui::LayoutItemView{
      .kind = kind, .slot = {}, .grow = grow, .controls = {}};
}

Element ControlElement(ElementKind kind, const ControlView* control,
                       float width) {
  return Element{.kind = kind,
                 .control = control,
                 .side = TimeSide::kPrimary,
                 .width = width,
                 .separator_width = 0,
                 .after = 0};
}

std::vector<umbra::ui::LayoutRegionView> TwoRows(
    const std::vector<ControlView>& controls) {
  using umbra::theme::LayoutItemKind;
  using umbra::ui::LayoutItemView;
  LayoutItemView progress = Item(LayoutItemKind::kProgress, true);
  LayoutItemView leading = Item(LayoutItemKind::kSlot, false);
  LayoutItemView trailing = Item(LayoutItemKind::kSlot, false);
  for (const ControlView& control : controls) {
    LayoutItemView* item = &trailing;
    if (control.slot == Slot::kProgress) {
      item = &progress;
    } else if (control.slot == Slot::kLeading) {
      item = &leading;
    }
    item->controls.push_back(control.id);
  }
  return {umbra::ui::LayoutRegionView{
      .name = "bottom",
      .surface = "band",
      .rows = {
          umbra::ui::LayoutRowView{.items = {std::move(progress)}},
          umbra::ui::LayoutRowView{
              .items = {
                  std::move(leading), Item(LayoutItemKind::kTimePrimary, false),
                  Item(LayoutItemKind::kSpacer, true), std::move(trailing)}}}}};
}

struct VolumePlan {
  bool up = false;
  float length = 0;
  bool right_group = false;
};

class Packer {
 public:
  explicit Packer(const LayoutInput& input)
      : input_(&input),
        style_(input.style),
        view_model_(input.view_model),
        metrics_(input.shaper->Metrics()),
        rtl_(input.view_model->modes.control_bar_rtl) {
    layout_.inset_touch_menu = TouchMenuInset(input).has_value();
    const auto& spacing = view_model_->layout.spacing;
    if (view_model_->layout.active && spacing.has_value() &&
        !view_model_->modes.ad_active) {
      edge_overlay_ = HoldsRows("bottom") && HoldsRows("edge");
      const BarConditions conditions = Conditions(edge_overlay_);
      edge_touch_ = conditions.edge && conditions.touch && !conditions.tv;
      spacing_ = BarSpacingFor(*spacing, conditions);
      if (spacing->captions_px > 0) {
        PlaceCaptions(spacing->captions_px);
      }
    }
  }

  [[nodiscard]] bool HoldsRows(std::string_view name) const {
    return std::ranges::any_of(
        view_model_->layout.regions, [name](const auto& region) {
          return region.name == name && !region.rows.empty();
        });
  }

  [[nodiscard]] static bool CombinesTime(
      const std::vector<umbra::ui::LayoutRegionView>& regions) {
    return !HasItem(regions, umbra::theme::LayoutItemKind::kTimePrimary) ||
           !HasItem(regions, umbra::theme::LayoutItemKind::kTimeSecondary);
  }

  static bool SplitsTime(umbra::ui::TimeMode mode) {
    return mode == umbra::ui::TimeMode::kSplitTotal ||
           mode == umbra::ui::TimeMode::kSplitRemaining;
  }

  [[nodiscard]] bool HidesUprightTotal() const {
    const auto& regions = view_model_->layout.regions;
    const auto bottom = std::ranges::find(regions, "bottom",
                                          &umbra::ui::LayoutRegionView::name);
    return !edge_overlay_ && bottom != regions.end() &&
           bottom->rows.size() == 1 &&
           (CombinesTime(regions) ||
            !SplitsTime(view_model_->progress.time_mode));
  }

  [[nodiscard]] BarConditions Conditions(bool edge) const {
    const auto& modes = view_model_->modes;
    return BarConditions{.viewport = input_->viewport,
                         .target = style_->target,
                         .touch = input_->volume_touch ||
                                  modes.layout == umbra::ui::Layout::kMobile,
                         .tv = modes.layout == umbra::ui::Layout::kTv,
                         .fullscreen = modes.presentation ==
                                       umbra::ui::PresentationMode::kFullscreen,
                         .edge = edge,
                         .glass = view_model_->layout.glass};
  }

  void PlaceCaptions(std::int64_t captions_px) {
    const auto& regions = view_model_->layout.regions;
    const auto bottom = std::ranges::find(regions, "bottom",
                                          &umbra::ui::LayoutRegionView::name);
    const auto& seek_bar = view_model_->seek_bar;
    LiveKind live = LiveKind::kNone;
    if (seek_bar.live) {
      const auto window = seek_bar.window_end_us - seek_bar.window_start_us;
      live = window >= kRewindWindowUs ? LiveKind::kRewind : LiveKind::kFixed;
    }
    const auto layout = view_model_->modes.layout;
    layout_.captions = CaptionPlacementFor(
        captions_px,
        CaptionConditions{
            .viewport = input_->viewport,
            .rows = bottom == regions.end() ? 0 : bottom->rows.size(),
            .touch =
                input_->volume_touch || layout == umbra::ui::Layout::kMobile,
            .tv = layout == umbra::ui::Layout::kTv,
            .edge = edge_overlay_,
            .glass =
                view_model_->layout.glass != umbra::ui::ControlGlass::kFull,
            .live = live});
  }

  Layout Run() {
    layout_.viewport = input_->viewport;
    const float width = ContentWidth();
    layout_.viewport_controls = ViewportControlsFor(
        Size{width, view_model_->modes.ad_active ? 0 : input_->viewport.height},
        spacing_.has_value() &&
            view_model_->modes.layout != umbra::ui::Layout::kTv);
    if (PlaceAdBar()) {
      return std::move(layout_);
    }
    if (layout_.viewport_controls == ViewportControls::kMinimal) {
      PlaceMinimal();
      PlaceContentElements(layout_, *input_, *style_);
      layout_.menu = PlaceMenu(*input_, layout_);
      return std::move(layout_);
    }
    const auto& modes = view_model_->modes;
    layout_.compact_ending = modes.compact_replay &&
                             IsNarrowLandscape(input_->viewport) &&
                             modes.phase == umbra::ui::PlaybackPhase::kEnded &&
                             !modes.ad_active && !modes.live_ended;
    const bool upright =
        layout_.viewport_controls == ViewportControls::kUpright;
    layout_.elapsed_time_only =
        upright ? HidesUprightTotal() : width < kSmallPlayerWidth;
    const auto& progress = view_model_->progress;
    layout_.resting_seek_visible =
        progress.visible && progress.idle == umbra::ui::IdleMode::kProgress &&
        (progress.awake || progress.rest != umbra::ui::ProgressRest::kHidden);
    layout_.clock_cycle =
        !layout_.elapsed_time_only && view_model_->progress.time_toggle &&
        view_model_->seek_bar.duration_known && !view_model_->seek_bar.live;
    const std::vector<umbra::ui::LayoutRegionView> regions =
        view_model_->layout.active ? view_model_->layout.regions
                                   : TwoRows(view_model_->controls.controls);
    has_clock_ =
        (upright || width >= kNarrowPlayerWidth) &&
        std::ranges::any_of(
            view_model_->controls.controls, [](const ControlView& control) {
              return control.visible && control.id == ControlId::kSeekBar;
            });
    layout_.combined_time = CombinesTime(regions);
    const std::string_view mark =
        SeparatorMark(view_model_->progress.time_separator);
    layout_.time_separator =
        spacing_.has_value() ? std::string(mark) : absl::StrCat(" ", mark, " ");
    layout_.time_separator_margin =
        spacing_.has_value() ? kTimeSeparatorMargin * Bar().scale : 0;
    RegionPlan top = Plan(regions, "top");
    RegionPlan centre = Plan(regions, "centre");
    RegionPlan bottom = Plan(regions, "bottom");
    RegionPlan edge = Plan(regions, "edge");
    PlaceAdBand(bottom.rows.empty() && !edge.rows.empty() ? edge : bottom);
    for (RegionPlan* region : {&top, &centre, &bottom, &edge}) {
      Wrap(*region);
    }
    if (!CentreFits(top, centre, bottom, edge)) {
      FoldIntoBottom(centre, bottom);
    }
    for (RegionPlan* region : {&top, &centre, &bottom, &edge}) {
      PlanVolume(*region, region == &edge, region == &top);
    }
    PlaceRegions(top, centre, bottom, edge);
    if (layout_.compact_ending) {
      const auto seek = std::ranges::find(layout_.controls, ControlId::kSeekBar,
                                          &ControlLayout::id);
      if (seek != layout_.controls.end()) {
        layout_.fading_seek = *seek;
        layout_.controls.erase(seek);
      }
      layout_.seek_hidden = true;
      layout_.resting_seek_visible = false;
    }
    PlaceReplay();
    PlaceContentElements(layout_, *input_, *style_);
    layout_.menu = PlaceMenu(*input_, layout_);
    layout_.centre_play = PlaceCentrePlay();
    PlaceVolume();
    return std::move(layout_);
  }

 private:
  [[nodiscard]] float ContentWidth() const {
    return view_model_->modes.ad_active
               ? static_cast<float>(kCompactPlayerWidth)
               : input_->viewport.width;
  }

  struct AdRow {
    std::vector<const ControlView*> start;
    std::vector<const ControlView*> end;
    std::size_t rows = 0;
    bool holds_play = false;
    bool holds_skip = false;
  };

  [[nodiscard]] AdRow ReadAdRow(const umbra::ui::LayoutRowView& row) const {
    AdRow found;
    for (const umbra::ui::LayoutItemView& item : row.items) {
      std::vector<const ControlView*>& side =
          found.holds_play ? found.end : found.start;
      for (const ControlId id : item.controls) {
        found.holds_play = found.holds_play || id == ControlId::kPlayPause;
        found.holds_skip = found.holds_skip || id == ControlId::kSkipAd;
        const ControlView* control =
            id == ControlId::kMute && input_->ad_speaker
                ? umbra::ui::FindControl(view_model_->controls.controls, id)
                : Visible(id);
        if (control != nullptr && id != ControlId::kPictureInPicture &&
            item.kind == umbra::theme::LayoutItemKind::kSlot) {
          side.push_back(control);
        }
      }
    }
    return found;
  }

  [[nodiscard]] std::optional<AdRow> FindAdRow() const {
    for (const umbra::ui::LayoutRegionView& region :
         view_model_->layout.regions) {
      if (!InStyledRegion(region.name)) {
        continue;
      }
      for (const umbra::ui::LayoutRowView& row : region.rows) {
        AdRow found = ReadAdRow(row);
        if (found.holds_play && found.holds_skip) {
          found.rows = region.rows.size();
          return found;
        }
      }
    }
    return std::nullopt;
  }

  struct AdItem {
    const ControlView* control = nullptr;
    float width = 0;
    std::optional<TextBlock> label;
    bool pill = false;
    bool icon = true;
    float after = 0;
  };

  [[nodiscard]] AdItem MeasureAdItem(const ControlView& control,
                                     const AdBarSizes& sizes) const {
    AdItem item{.control = &control,
                .width = sizes.box,
                .label = std::nullopt,
                .pill = false,
                .icon = true,
                .after = 0};
    const umbra::ui::ModesSection& modes = view_model_->modes;
    std::string text;
    if (control.id == ControlId::kSkipAd) {
      if (ShowsAdCountdown(modes)) {
        text = input_->catalogue->Resolve(
            "ad.countdown_compact",
            {umbra::ui::TextArg{.name = "seconds",
                                .value = modes.ad_countdown_seconds}});
      } else {
        text = input_->catalogue->Resolve("ad.skip", {});
      }
      item.icon = control.enabled && sizes.skip_icon;
    } else if (control.id != ControlId::kAdLearnMore) {
      return item;
    } else if (sizes.learn_more_text) {
      text = input_->catalogue->Resolve(control.label_key, {});
    }
    item.pill = true;
    if (text.empty()) {
      item.width = sizes.pill_icon + (2 * sizes.icon_pill.padding);
      return item;
    }
    item.label = MakeBlock(*input_->shaper, *input_->catalogue, std::move(text),
                           sizes.pill_text);
    item.width = (item.label->shaped.advance * sizes.pill_text) +
                 (2 * sizes.pill.padding) +
                 (item.icon ? sizes.pill_gap + sizes.pill_icon : 0.0F);
    return item;
  }

  [[nodiscard]] static float AdWidth(const std::vector<AdItem>& items,
                                     float gap) {
    float width = 0;
    for (const AdItem& item : items) {
      width += item.width + (width > 0 ? gap : 0.0F);
    }
    return width;
  }

  void PlaceAdItem(AdItem item, float x, float centre,
                   const AdBarSizes& sizes) {
    const Rect line{0, 0, input_->viewport.width, 0};
    const AdPillSize& pill =
        item.label.has_value() ? sizes.pill : sizes.icon_pill;
    const float height = item.pill ? pill.height : sizes.box;
    const float over = item.pill ? pill.over : sizes.over;
    const float under = item.pill ? pill.under : sizes.under;
    const float width = item.width - item.after;
    const Rect box{line.FromStart(x, width, rtl_), centre - (height / 2), width,
                   height};
    if (item.control->id == ControlId::kMute) {
      volume_speaker_ = box;
      volume_after_ = item.after;
    }
    Rect hit{box.x - sizes.across, box.y - over, box.width + (2 * sizes.across),
             over + height + under};
    ControlLayout placed = PlaceControl(*item.control, box, *style_, rtl_);
    if (item.control->leads_ads) {
      if (!item.control->visible) {
        if (layout_.ad_bar.has_value()) {
          layout_.ad_bar->speaker =
              AdSpeaker{.icon = placed.icon, .icon_id = placed.icon_id};
        }
        return;
      }
      const AdSoundSize& sound = sizes.sound;
      const float reach = sound.before + box.width + sound.after;
      hit = Rect{line.FromStart(x - sound.before, reach, rtl_),
                 box.y - sound.over, reach, sound.over + height + sound.under};
    } else if (item.control->id == ControlId::kFullscreen) {
      const float reach = sizes.sound.screen_before + box.width + sizes.across;
      hit.x = line.FromStart(x - sizes.sound.screen_before, reach, rtl_);
      hit.width = reach;
    }
    placed.hit = hit;
    placed.region = "bottom";
    if (item.pill) {
      placed.pill = PillFace{.box = box,
                             .solid = item.control->id == ControlId::kSkipAd &&
                                      item.control->enabled};
      const float icon_x = item.width - pill.padding - sizes.pill_icon;
      placed.icon = item.icon
                        ? Rect{box.FromStart(icon_x, sizes.pill_icon, rtl_),
                               centre - (sizes.pill_icon / 2), sizes.pill_icon,
                               sizes.pill_icon}
                        : Rect{};
      if (item.label.has_value()) {
        TextBlock& label = *item.label;
        label.origin =
            Point{box.FromStart(pill.padding,
                                label.shaped.advance * label.font_size, rtl_),
                  BaselineIn(metrics_, label.font_size, box.y, box.height)};
        placed.label = std::move(label);
      }
    }
    layout_.controls.push_back(std::move(placed));
  }

  void PlaceAdItems(std::vector<AdItem> items, float x, float centre,
                    const AdBarSizes& sizes) {
    for (AdItem& item : items) {
      const float width = item.width;
      PlaceAdItem(std::move(item), x, centre, sizes);
      x += width + sizes.button_gap;
    }
  }

  [[nodiscard]] std::optional<AdLabels> ReadAdLabels(
      const AdBarSizes& sizes) const {
    const umbra::ui::ModesSection& modes = view_model_->modes;
    if (!sizes.shows_badge || !modes.ad_show_pod_position ||
        modes.ad_pod_size <= 0) {
      return std::nullopt;
    }
    const std::vector<umbra::ui::TextArg> position = {
        umbra::ui::TextArg{
            .name = "index",
            .value = static_cast<std::int64_t>(modes.ad_pod_index)},
        umbra::ui::TextArg{
            .name = "count",
            .value = static_cast<std::int64_t>(modes.ad_pod_size)}};
    return AdLabels{
        .full = input_->catalogue->Resolve("ad.pod_position", position),
        .brief =
            input_->catalogue->Resolve("ad.pod_position_compact", position),
        .shortened = sizes.short_badge};
  }

  [[nodiscard]] std::optional<TextBlock> AdBadge(
      const std::optional<AdLabels>& labels, const AdBarSizes& sizes) const {
    if (!labels.has_value()) {
      return std::nullopt;
    }
    return MakeBlock(*input_->shaper, *input_->catalogue,
                     labels->shortened ? labels->brief : labels->full,
                     sizes.badge_text);
  }

  [[nodiscard]] std::vector<AdItem> MeasureAdItems(
      const std::vector<const ControlView*>& controls,
      const AdBarSizes& sizes) const {
    const bool volume = ShowsAdVolume(input_->viewport, Conditions(false).touch,
                                      Conditions(false).tv);
    std::vector<AdItem> items;
    for (const ControlView* control : controls) {
      if (control->id == ControlId::kVolume ||
          (control->id == ControlId::kAdLearnMore && sizes.thin) ||
          (control->id == ControlId::kMute && !volume && !control->leads_ads)) {
        continue;
      }
      items.push_back(MeasureAdItem(*control, sizes));
    }
    return items;
  }

  void OpenAdVolume(std::vector<AdItem>& items, float room, bool in_line,
                    bool right_group) {
    const ControlView* volume = Visible(ControlId::kVolume);
    const auto mute = std::ranges::find_if(items, [](const AdItem& item) {
      return item.control->id == ControlId::kMute;
    });
    if (volume == nullptr || mute == items.end() || Conditions(false).tv) {
      return;
    }
    const float length = FittedVolumeLength(
        PreferredVolumeLength(input_->viewport.width, in_line), room);
    if (length <= 0) {
      return;
    }
    volume_plan_ =
        VolumePlan{.up = false, .length = length, .right_group = right_group};
    mute->after = VolumeSideExtent(length) * VolumeOpenness();
    mute->width += mute->after;
  }

  bool PlaceAdBar() {
    const auto& spacing = view_model_->layout.spacing;
    const auto [width, height] = input_->viewport;
    if (!view_model_->modes.ad_active || !view_model_->layout.active ||
        !spacing.has_value() || width <= 0) {
      return false;
    }
    const std::optional<AdRow> row = FindAdRow();
    if (!row.has_value()) {
      return false;
    }
    const bool compact_actions =
        view_model_->modes.compact_ad_actions &&
        view_model_->modes.ad_owner == umbra::ui::AdInputOwner::kUi &&
        IsNarrowLandscape(input_->viewport);
    const bool edge =
        !compact_actions && HoldsRows("bottom") && HoldsRows("edge");
    const BarConditions conditions = Conditions(edge);
    const BarSpacing usual = BarSpacingFor(*spacing, Conditions(false));
    const auto& progress = view_model_->progress.style;
    const float track =
        progress.has_value()
            ? static_cast<float>(progress->rest_height_px) * usual.scale
            : style_->tight;
    const auto is_pill = [](const ControlView* control) {
      return control->id == ControlId::kSkipAd ||
             control->id == ControlId::kAdLearnMore;
    };
    const AdBarSizes sizes = AdBarSizesFor(
        usual, AdBarConditions{
                   .viewport = input_->viewport,
                   .target = style_->target,
                   .track = track,
                   .rows = compact_actions ? 1 : row->rows,
                   .touch = conditions.touch,
                   .tv = conditions.tv,
                   .edge = edge,
                   .glass = conditions.glass != umbra::ui::ControlGlass::kFull,
                   .pills = std::ranges::any_of(row->start, is_pill) ||
                            std::ranges::any_of(row->end, is_pill),
                   .compact_actions = compact_actions});
    PlaceAdSurfaces(sizes);
    PlaceAdRow(*row, sizes, track, edge);
    return true;
  }

  void PlaceAdSurfaces(const AdBarSizes& sizes) {
    const auto [width, height] = input_->viewport;
    layout_.band = Rect{0, height - sizes.band, width, sizes.band};
    layout_.provider_reserved = Rect{0, 0, width, layout_.band.y};
    AdBarLayout bar;
    bar.backdrop = layout_.band;
    if (sizes.panel_side > 0) {
      const float panel = sizes.above + sizes.row + sizes.below;
      bar.panel =
          Rect{sizes.panel_side, height - panel, width - (2 * sizes.panel_side),
               panel - sizes.panel_bottom};
      bar.panel_radius = sizes.panel_radius;
    }
    bar.badge_radius = sizes.badge_radius;
    if (ShowsAdCountdown(view_model_->modes)) {
      bar.countdown = input_->catalogue->Resolve(
          "ad.countdown",
          {umbra::ui::TextArg{
              .name = "seconds",
              .value = view_model_->modes.ad_countdown_seconds}});
    }
    layout_.ad_bar = std::move(bar);
  }

  struct AdContent {
    std::vector<AdItem> start;
    std::vector<AdItem> end;
    std::optional<TextBlock> badge;
    std::optional<AdLabels> labels;
    float clock = 0;
    bool in_line = false;
    bool shows_track = false;
  };

  [[nodiscard]] float AdClockWidth(const AdBarSizes& sizes) const {
    const std::optional<umbra::ui::AdPlayback>& ad = view_model_->seek_bar.ad;
    if (!ad.has_value() || !ad->duration_us.has_value()) {
      return 0;
    }
    return input_->shaper->ShapeClock(FormatClock(*ad->duration_us, false))
               .advance *
           sizes.status_text;
  }

  [[nodiscard]] static float BadgeWidth(const std::optional<TextBlock>& badge,
                                        const AdBarSizes& sizes) {
    return badge.has_value() ? (badge->shaped.advance * badge->font_size) +
                                   (2 * sizes.badge_padding_x)
                             : 0.0F;
  }

  [[nodiscard]] float SpareAdWidth(const AdContent& content,
                                   const AdBarSizes& sizes) const {
    const float badge = BadgeWidth(content.badge, sizes);
    const float between =
        badge > 0 && content.clock > 0 ? sizes.status_gap : 0.0F;
    const float status = badge + between + content.clock;
    const float track = content.in_line && content.shows_track
                            ? sizes.minimum_track + sizes.gap
                            : 0.0F;
    return input_->viewport.width - (2 * sizes.side) -
           AdWidth(content.start, sizes.button_gap) -
           (status > 0 ? sizes.gap + status : 0.0F) - sizes.gap - track -
           AdWidth(content.end, sizes.button_gap);
  }

  void GiveWay(AdBarStep step, AdContent& content,
               const AdBarSizes& sizes) const {
    switch (step) {
      case AdBarStep::kLine:
        content.shows_track = content.shows_track && !content.in_line;
        break;
      case AdBarStep::kShortLabel:
        if (content.labels.has_value()) {
          content.labels->shortened = true;
          content.badge = AdBadge(content.labels, sizes);
        }
        break;
      case AdBarStep::kTime:
        content.clock = 0;
        break;
      case AdBarStep::kLabel:
        content.labels.reset();
        content.badge.reset();
        break;
    }
  }

  [[nodiscard]] int FitAdContent(AdContent& content,
                                 const AdBarSizes& sizes) const {
    int steps = 0;
    const auto more = [&] {
      return input_->ad_steps.has_value() ? steps < *input_->ad_steps
                                          : SpareAdWidth(content, sizes) < 0;
    };
    while (!sizes.thin && steps < kAdBarSteps && more()) {
      ++steps;
      GiveWay(static_cast<AdBarStep>(steps), content, sizes);
    }
    return steps;
  }

  void PlaceAdBadge(TextBlock badge, float x, float centre,
                    const AdBarSizes& sizes) {
    const Rect line{0, 0, input_->viewport.width, 0};
    const float text = badge.shaped.advance * badge.font_size;
    const float width = text + (2 * sizes.badge_padding_x);
    const float height =
        (badge.font_size * kTimeLineHeight) + (2 * sizes.badge_padding_y);
    const Rect box{line.FromStart(x, width, rtl_), centre - (height / 2), width,
                   height};
    badge.origin =
        Point{box.FromStart(sizes.badge_padding_x, text, rtl_),
              BaselineIn(metrics_, badge.font_size, box.y, box.height)};
    if (layout_.ad_bar.has_value()) {
      layout_.ad_bar->badge = box;
    }
    layout_.ad_position = std::move(badge);
  }

  [[nodiscard]] Rect AdTrackRect(const AdContent& content,
                                 const AdBarSizes& sizes, float x,
                                 float thickness) const {
    const auto [width, height] = input_->viewport;
    const float centre = height - sizes.below - (sizes.row / 2);
    if (!content.shows_track) {
      return Rect{};
    }
    if (sizes.stacked) {
      return Rect{sizes.side,
                  centre - (sizes.row / 2) - sizes.row_gap - thickness,
                  width - (2 * sizes.side), thickness};
    }
    if (sizes.thin) {
      return Rect{0, height - kThinAdLine, width, kThinAdLine};
    }
    if (!content.in_line) {
      return Rect{sizes.edge_inset, height - thickness,
                  width - (2 * sizes.edge_inset), thickness};
    }
    const float from =
        x + content.clock + (content.clock > 0 ? sizes.gap : 0.0F);
    const float span = width - sizes.side -
                       AdWidth(content.end, sizes.button_gap) - sizes.gap -
                       from;
    return Rect{Rect{0, 0, width, 0}.FromStart(from, span, rtl_),
                centre - (thickness / 2), span, thickness};
  }

  void PlaceAdRow(const AdRow& row, const AdBarSizes& sizes, float track,
                  bool edge) {
    const auto [width, height] = input_->viewport;
    const float centre = height - sizes.below - (sizes.row / 2);
    const bool plays = view_model_->seek_bar.ad.has_value();
    AdContent content;
    content.start = MeasureAdItems(row.start, sizes);
    content.end = MeasureAdItems(row.end, sizes);
    content.labels = ReadAdLabels(sizes);
    content.badge = AdBadge(content.labels, sizes);
    content.clock = sizes.thin ? 0.0F : AdClockWidth(sizes);
    content.in_line = !sizes.stacked && !edge && !sizes.thin;
    content.shows_track = plays && sizes.shows_track;
    const bool line = content.shows_track;
    const int steps = FitAdContent(content, sizes);
    AdBarLayout& bar =
        layout_.ad_bar.has_value() ? *layout_.ad_bar : layout_.ad_bar.emplace();
    bar.labels = content.labels;
    bar.steps = steps;
    bar.gave_way = steps > 1 || line != content.shows_track;
    bar.speaker_room = content.in_line && content.shows_track
                           ? sizes.box + sizes.button_gap
                           : 0.0F;
    const float spare = SpareAdWidth(content, sizes);
    const bool line_shared = content.in_line && content.shows_track;
    const float room =
        spare + (line_shared
                     ? std::max(0.0F, sizes.minimum_track - kVolumeAdLineKept)
                     : 0.0F);
    OpenAdVolume(content.start, room, line_shared, false);
    OpenAdVolume(content.end, room, line_shared, true);
    const float end = AdWidth(content.end, sizes.button_gap);
    PlaceAdItems(content.start, sizes.side, centre, sizes);
    PlaceAdItems(content.end, width - sizes.side - end, centre, sizes);
    PlaceVolume();
    float x = sizes.side + AdWidth(content.start, sizes.button_gap) + sizes.gap;
    if (content.badge.has_value()) {
      const float badge = BadgeWidth(content.badge, sizes);
      PlaceAdBadge(*std::move(content.badge), x, centre, sizes);
      x += badge + (content.clock > 0 ? sizes.status_gap : 0.0F);
    }
    if (!plays) {
      return;
    }
    const float row_top = centre - (sizes.row / 2);
    layout_.ad_track = AdTrackLayout{
        .track = AdTrackRect(content, sizes, x, track),
        .clock = Rect{Rect{0, 0, width, 0}.FromStart(x, content.clock, rtl_),
                      row_top, content.clock, sizes.row},
        .font_size = sizes.status_text,
        .baseline = BaselineIn(metrics_, sizes.status_text, row_top, sizes.row),
        .rtl = rtl_,
        .square = sizes.thin};
  }

  void PlaceMinimal() {
    const auto [width, height] = input_->viewport;
    if (const ControlView* fullscreen = Visible(ControlId::kFullscreen)) {
      const float target = style_->target;
      const Rect hit{
          rtl_ ? kMinimalBarInset : width - kMinimalBarInset - target,
          height - kMinimalBarBottom - target, target, target};
      ControlLayout placed = PlaceControl(*fullscreen, hit, *style_, rtl_);
      placed.region = "bottom";
      layout_.controls.push_back(std::move(placed));
      layout_.band = Rect{0, hit.y, width, height - hit.y};
    }
    PlaceReplay();
    if (const ControlView* play = Visible(ControlId::kPlayPause);
        play != nullptr && layout_.Find(ControlId::kReplayCentre) == nullptr) {
      const float target =
          std::max(style_->target, static_cast<float>(kMinimalPlaySize));
      const Rect hit{(width - target) / 2,
                     (height * kMinimalPlayCentreRatio) - (target / 2), target,
                     target};
      ControlLayout placed = PlaceControl(*play, hit, *style_, rtl_);
      const float icon_half = static_cast<float>(kMinimalPlayIconSize) / 2.0F;
      placed.icon = Rect{hit.Centre().x - icon_half, hit.Centre().y - icon_half,
                         kMinimalPlayIconSize, kMinimalPlayIconSize};
      placed.region = "centre";
      layout_.controls.push_back(std::move(placed));
    }
    if (view_model_->progress.visible ||
        Visible(ControlId::kSeekBar) != nullptr) {
      layout_.minimal_track =
          Rect{0, height - kMinimalTrackHeight, width, kMinimalTrackHeight};
    }
  }

  static bool HasItem(const std::vector<umbra::ui::LayoutRegionView>& regions,
                      umbra::theme::LayoutItemKind kind) {
    return std::ranges::any_of(regions, [kind](const auto& region) {
      return std::ranges::any_of(region.rows, [kind](const auto& row) {
        return std::ranges::any_of(
            row.items, [kind](const auto& item) { return item.kind == kind; });
      });
    });
  }

  [[nodiscard]] const ControlView* Visible(ControlId id) const {
    const ControlView* control =
        umbra::ui::FindControl(view_model_->controls.controls, id);
    return control != nullptr && control->visible ? control : nullptr;
  }

  [[nodiscard]] bool HidesHdr() const {
    if (ThemedUpright(*input_)) {
      return view_model_->layout.name == "inline" ||
             Visible(ControlId::kLive) != nullptr;
    }
    return input_->viewport.width < kCompactPlayerWidth;
  }

  [[nodiscard]] const ControlView* Placed(ControlId id) const {
    if (id == ControlId::kReplayCentre ||
        (id == ControlId::kPlayPause &&
         (TouchReplayOnly() ||
          (layout_.compact_ending &&
           view_model_->modes.layout != umbra::ui::Layout::kTv &&
           !UpNextCardWanted(*input_) && Visible(ControlId::kReplayCentre)) ||
          (TouchCentreAvailable() &&
           view_model_->modes.touch_play_button ==
               umbra::ui::TouchPlayButton::kCentre))) ||
        !umbra::ui::AllowsViewportControl(layout_.viewport_controls, id) ||
        (id == ControlId::kHdr && HidesHdr()) ||
        (id == ControlId::kVolume &&
         (view_model_->modes.layout == umbra::ui::Layout::kTv ||
          Visible(ControlId::kMute) != nullptr))) {
      return nullptr;
    }
    if (id == ControlId::kSeekBar && view_model_->progress.visible) {
      return umbra::ui::FindControl(view_model_->controls.controls, id);
    }
    return Visible(id);
  }

  void PlaceReplay() {
    const ControlView* replay = umbra::ui::FindControl(
        view_model_->controls.controls, ControlId::kReplayCentre);
    if (replay == nullptr || !view_model_->modes.chrome_visible) {
      return;
    }
    const auto [width, height] = input_->viewport;
    const bool upright = ThemedUpright(*input_);
    if ((view_model_->modes.touch_input ||
         (!upright && width < kCompactPlayerWidth)) &&
        UpNextCardWanted(*input_)) {
      return;
    }
    const umbra::theme::ReplaySize& size =
        upright ? umbra::theme::kDefaultReplaySize : ReplaySizeFor(width);
    const bool narrow =
        !upright && width < umbra::theme::kNarrowReplaySizes.back().below_width;
    const float target = layout_.compact_ending
                             ? size.target
                             : std::max(size.target, style_->target);
    const float centre_y =
        height * (layout_.compact_ending ||
                          (TouchReplayOnly() && width < kNarrowPlayerWidth)
                      ? 0.5F
                  : upright ? kUpNextUprightReplayCentre
                            : size.centre_fraction);
    float icon = size.icon;
    const auto kind = view_model_->layout.centre_play;
    if (style_->ReplayDiscColour().has_value() ||
        kind == umbra::ui::CentrePlay::kDisc ||
        kind == umbra::ui::CentrePlay::kGlass) {
      icon = narrow ? umbra::theme::kNarrowReplayDiscIcon
                    : umbra::theme::kReplayDiscIcon;
    }
    const Rect hit{(width - target) / 2, centre_y - (target / 2), target,
                   target};
    const bool overlaps_control = std::ranges::any_of(
        layout_.controls, [this, &hit](const ControlLayout& control) {
          const Rect obstacle =
              layout_.compact_ending ? control.icon : control.hit;
          return !hit.Intersected(obstacle).Empty();
        });
    const bool overlaps_band =
        !layout_.compact_ending &&
        layout_.viewport_controls != ViewportControls::kMinimal &&
        !hit.Intersected(layout_.band).Empty();
    if (width < target || hit.y < 0 || hit.Bottom() > height ||
        overlaps_control || overlaps_band) {
      return;
    }
    if (layout_.compact_ending) {
      for (ControlLayout& other : layout_.controls) {
        if (other.hit.Intersected(hit).Empty()) {
          continue;
        }
        if (other.icon.x >= hit.Right()) {
          const float right = other.hit.Right();
          other.hit.x = hit.Right();
          other.hit.width = right - other.hit.x;
        } else if (other.icon.Right() <= hit.x) {
          other.hit.width = hit.x - other.hit.x;
        } else if (other.icon.y >= hit.Bottom()) {
          const float bottom = other.hit.Bottom();
          other.hit.y = hit.Bottom();
          other.hit.height = bottom - other.hit.y;
        }
      }
    }
    ControlLayout control = PlaceControl(*replay, hit, *style_, rtl_);
    control.icon = Rect{(width - icon) / 2, centre_y - (icon / 2), icon, icon};
    layout_.controls.push_back(std::move(control));
  }

  [[nodiscard]] bool TouchReplayOnly() const {
    const auto& modes = view_model_->modes;
    return modes.touch_input && modes.layout != umbra::ui::Layout::kTv &&
           modes.phase == umbra::ui::PlaybackPhase::kEnded &&
           !modes.ad_active &&
           (!modes.statistics || !modes.statistics->panel) &&
           !UpNextCardWanted(*input_) && Visible(ControlId::kReplayCentre);
  }

  [[nodiscard]] bool TouchCentreAvailable() const {
    const auto& modes = view_model_->modes;
    return modes.touch_input && modes.layout != umbra::ui::Layout::kTv &&
           input_->viewport.width >= kNarrowPlayerWidth &&
           view_model_->layout.active &&
           view_model_->layout.centre_play != umbra::ui::CentrePlay::kNone &&
           !modes.ad_active &&
           (!modes.statistics || !modes.statistics->panel) &&
           !UpNextCardWanted(*input_);
  }

  [[nodiscard]] std::optional<CentrePlayLayout> PlaceCentrePlay() const {
    const umbra::ui::ModesSection& modes = view_model_->modes;
    const umbra::ui::CentrePlay kind = view_model_->layout.centre_play;
    const ControlView* play = Visible(ControlId::kPlayPause);
    if (kind == umbra::ui::CentrePlay::kNone || !view_model_->layout.active ||
        play == nullptr || !play->enabled || modes.ad_active ||
        modes.suspended || layout_.error.has_value() ||
        layout_.menu.has_value() ||
        (modes.touch_input &&
         (!TouchCentreAvailable() ||
          modes.touch_play_button == umbra::ui::TouchPlayButton::kBar)) ||
        modes.phase == umbra::ui::PlaybackPhase::kEnded ||
        modes.phase == umbra::ui::PlaybackPhase::kError) {
      return std::nullopt;
    }
    const bool holds_disc = DiscCentrePlay(kind);
    if (!holds_disc && !TouchCentreAvailable() &&
        (modes.spinner || modes.phase == umbra::ui::PlaybackPhase::kLoading)) {
      return std::nullopt;
    }
    const bool tv = modes.layout == umbra::ui::Layout::kTv;
    const float scale = tv ? kTvControlScale : 1.0F;
    const auto [width, height] = input_->viewport;
    const CentrePlayTier* narrow = nullptr;
    const bool upright =
        layout_.viewport_controls == ViewportControls::kUpright;
    for (const CentrePlayTier& candidate : kNarrowCentrePlay) {
      if (!upright && width / scale < candidate.below) {
        narrow = &candidate;
        break;
      }
    }
    const bool wide = narrow == nullptr;
    const CentrePlayTier& tier = wide ? kWideCentrePlay : *narrow;
    if (tier.box <= 0) {
      return std::nullopt;
    }
    const bool bare = kind == umbra::ui::CentrePlay::kBare;
    float icon = bare ? tier.bare_icon : tier.disc_icon;
    if (bare && wide &&
        std::ranges::any_of(
            view_model_->layout.regions,
            [](const auto& region) { return region.name == "edge"; })) {
      icon = kEdgeCentrePlayIcon;
    }
    const Point centre{width / 2, height * tier.centre};
    const auto square = [centre](float side) {
      return Rect{centre.x - (side / 2), centre.y - (side / 2), side, side};
    };
    const IconId icon_id = IconFromToken(play->icon_token);
    const bool touch = TouchCentreAvailable();
    const bool scrubbing = view_model_->seek_bar.scrub.has_value();
    const bool loading = (holds_disc || touch) && modes.spinner;
    const bool waiting = (holds_disc || touch) &&
                         modes.phase == umbra::ui::PlaybackPhase::kLoading;
    const bool shown =
        loading || waiting || (touch ? !scrubbing : icon_id == IconId::kPlay);
    return CentrePlayLayout{.box = square(tier.box * scale),
                            .icon = square(icon * scale),
                            .icon_id = icon_id,
                            .kind = kind,
                            .shown = shown,
                            .pressable = shown &&
                                         (touch || (!loading && !waiting)) &&
                                         !tv && modes.chrome_visible,
                            .loading = loading};
  }

  [[nodiscard]] float VolumeOpenness() const {
    return input_->volume_openness.value_or(input_->volume_open ? 1.0F : 0.0F);
  }

  [[nodiscard]] bool SeekSharesThemeRowWithMute() const {
    for (const auto& region : view_model_->layout.regions) {
      for (const auto& row : region.rows) {
        const bool mute = std::ranges::any_of(row.items, [](const auto& item) {
          return std::ranges::find(item.controls, ControlId::kMute) !=
                 item.controls.end();
        });
        if (mute) {
          return std::ranges::any_of(row.items, [](const auto& item) {
            return item.kind == umbra::theme::LayoutItemKind::kProgress;
          });
        }
      }
    }
    return false;
  }

  void PlanVolumeBeside(const RowPlan& row, Element& speaker, bool right_group,
                        bool flush, bool overhead) {
    const float width = input_->viewport.width;
    const bool in_line =
        row.flex.has_value() && row.flex->kind == ElementKind::kSeek;
    const bool wrapped = !in_line && SeekSharesThemeRowWithMute();
    const bool upwards = view_model_->layout.volume_direction ==
                             umbra::ui::VolumeDirection::kUpwards &&
                         !view_model_->modes.ad_active && !overhead &&
                         width >= kSmallPlayerWidth &&
                         input_->viewport.height >= kVolumeUpRoom &&
                         !(view_model_->seek_bar.live && wrapped);
    if (upwards) {
      volume_plan_ = VolumePlan{
          .up = true, .length = kVolumeUpLength, .right_group = right_group};
      return;
    }
    float used = RowWidth(row);
    if (in_line) {
      const float kept =
          view_model_->modes.ad_active ? kVolumeAdLineKept : kVolumeLineKept;
      used -= std::max(0.0F, row.flex->width - kept);
    }
    const float length =
        FittedVolumeLength(PreferredVolumeLength(width, in_line),
                           width - (2 * SidePad(row, flush)) - used);
    if (length <= 0) {
      return;
    }
    volume_plan_ =
        VolumePlan{.up = false, .length = length, .right_group = right_group};
    speaker.after = VolumeSideExtent(length) * VolumeOpenness();
    speaker.width += speaker.after;
  }

  void PlanVolume(RegionPlan& region, bool flush, bool overhead) {
    const umbra::ui::ModesSection& modes = view_model_->modes;
    if (modes.layout == umbra::ui::Layout::kTv ||
        Visible(ControlId::kVolume) == nullptr) {
      return;
    }
    for (RowPlan& row : region.rows) {
      for (std::vector<Element>* side : {&row.start, &row.end}) {
        const auto speaker =
            std::ranges::find_if(*side, [](const Element& element) {
              return element.control != nullptr &&
                     element.control->id == ControlId::kMute;
            });
        if (speaker != side->end()) {
          PlanVolumeBeside(row, *speaker, side == &row.end, flush, overhead);
          return;
        }
      }
    }
  }

  [[nodiscard]] std::optional<float> CapsuleBarTop() const {
    if (view_model_->layout.glass == umbra::ui::ControlGlass::kFull) {
      return std::nullopt;
    }
    for (const SurfaceArea& surface : layout_.surfaces) {
      if (surface.region == "bottom") {
        return surface.area.y;
      }
    }
    return std::nullopt;
  }

  [[nodiscard]] float VolumeThickness() const {
    const float scale = Bar().scale;
    const auto& style = view_model_->progress.style;
    const float rest = style.has_value()
                           ? static_cast<float>(style->rest_height_px) * scale
                           : kVolumeRestTrack;
    const float awake = style.has_value()
                            ? static_cast<float>(style->awake_height_px) * scale
                            : kVolumeAwakeTrack;
    const float grown = input_->volume_thickening.value_or(
        input_->volume_pointed || input_->volume_touch ? 1.0F : 0.0F);
    return rest + ((awake - rest) * grown);
  }

  void PlaceVolume() {
    const ControlLayout* mute = layout_.Find(ControlId::kMute);
    const ControlView* volume = Visible(ControlId::kVolume);
    if (!volume_plan_.has_value() || mute == nullptr || volume == nullptr ||
        view_model_->menu.open) {
      return;
    }
    const Rect button = mute->hit;
    const std::string_view region = mute->region;
    const float openness = VolumeOpenness();
    const float thickness = VolumeThickness();
    const Rect screen{0, 0, input_->viewport.width, input_->viewport.height};
    Rect hit;
    Rect track;
    std::optional<Rect> drawn;
    layout_.volume_available = true;
    layout_.volume_right_group = volume_plan_->right_group && !volume_plan_->up;
    if (volume_plan_->up) {
      const UpwardVolume upward = PlaceUpwardVolume(
          volume_speaker_, CapsuleBarTop(), input_->volume_touch,
          input_->viewport.width, thickness);
      hit = upward.hit;
      track = upward.track;
      const Rect body = RevealedVolumeBody(upward.body, openness);
      drawn = track.Intersected(body);
      if (CapsuleBarTop().has_value()) {
        layout_.volume_body = body;
      }
    } else {
      track =
          SideVolumeTrack(volume_speaker_, volume_after_, volume_plan_->length,
                          volume_plan_->right_group, rtl_, thickness);
      hit = Rect{track.x - kVolumeGrabEnd, track.Centre().y - (kVolumeGrab / 2),
                 track.width + (2 * kVolumeGrabEnd), kVolumeGrab};
      if (edge_overlay_) {
        hit.height = std::min(
            hit.height, input_->viewport.height - kVolumeEdgeSeekArea - hit.y);
      }
      drawn = DrawnSideVolumeTrack(volume_speaker_, volume_plan_->length,
                                   openness, rtl_, thickness);
    }
    ControlLayout placed =
        PlaceControl(*volume, hit.Intersected(screen), *style_, rtl_);
    placed.vertical = volume_plan_->up;
    placed.track = track;
    placed.drawn = drawn;
    placed.region = region;
    const umbra::ui::ProgressKnob knob = view_model_->progress.knob;
    const bool shown = knob == umbra::ui::ProgressKnob::kAlways ||
                       (knob == umbra::ui::ProgressKnob::kAwake &&
                        (input_->volume_pointed || input_->volume_touch));
    placed.knob_diameter = shown ? kVolumeKnob : 0;
    if (!input_->volume_open) {
      layout_.closed_volume = std::move(placed);
      return;
    }
    layout_.volume_hover = hit.United(button);
    layout_.controls.push_back(std::move(placed));
  }

  [[nodiscard]] float ClockWidth(TimeSide side,
                                 bool clock_in_progress_row) const {
    const std::string text =
        TimeText(view_model_->seek_bar, view_model_->progress.time_mode, side,
                 layout_.combined_time, 0, *input_->catalogue, true,
                 layout_.elapsed_time_only, layout_.time_separator);
    const float margins = text.find(layout_.time_separator) == std::string::npos
                              ? 0
                              : 2 * layout_.time_separator_margin;
    const float font = TimeFont();
    const float measured =
        text.empty()
            ? 0.0F
            : (input_->shaper->ShapeClock(text).advance * font) + margins;
    const auto& seek = view_model_->seek_bar;
    if (!seek.live || !clock_in_progress_row || layout_.combined_time ||
        !spacing_.has_value() || side != TimeSide::kPrimary ||
        !SplitsTime(view_model_->progress.time_mode)) {
      return measured;
    }
    const auto length = seek.window_end_us - seek.window_start_us;
    float cells = kLiveClockCells;
    if (length >= kMicrosecondsPerHour) {
      cells = kLiveClockHourCells;
    } else if (length >= kLiveClockTwoDigitMinutes) {
      cells = kLiveClockLongCells;
    }
    return std::max(measured,
                    cells * input_->shaper->ShapeClock("0").advance * font);
  }

  [[nodiscard]] BarSpacing Bar() const {
    return spacing_.value_or(BarSpacing{});
  }

  [[nodiscard]] float TimeFont() const {
    if (view_model_->seek_bar.live && !view_model_->modes.ad_active &&
        spacing_.has_value() &&
        view_model_->modes.layout == umbra::ui::Layout::kTv) {
      const float font = style_->font_body / kTvControlScale;
      const float width = ContentWidth();
      if (width < kSmallBarWidth) {
        return std::min(font, kSmallBar.text);
      }
      if (width < kCompactBarWidth) {
        return std::min(font, kCompactBar.text);
      }
      return font;
    }
    const float base = view_model_->seek_bar.live && !spacing_.has_value()
                           ? kLiveClockFont
                           : style_->font_body;
    return std::min(base, Bar().text.value_or(base));
  }

  [[nodiscard]] static bool InStyledRegion(std::string_view name) {
    return name == "bottom" || name == "edge";
  }

  [[nodiscard]] float GapBetween(const Element& first, const Element& second,
                                 bool styled) const {
    if (second.separator_width > 0 && first.control != nullptr &&
        first.control->id == ControlId::kLive) {
      return kLiveClockSeparatorMargin;
    }
    if (!styled) {
      return style_->tight;
    }
    if (first.control != nullptr && second.control != nullptr &&
        first.control->id == ControlId::kPlayPause &&
        second.control->id == ControlId::kMute) {
      return edge_touch_ || input_->volume_touch
                 ? std::max(Bar().gap, kTouchButtonGap)
                 : Bar().gap;
    }
    return IsButton(first) && IsButton(second) ? Bar().button_gap : Bar().gap;
  }

  [[nodiscard]] float RowGap(bool styled) const {
    return styled ? Bar().gap : style_->tight;
  }

  [[nodiscard]] float Total(const std::vector<Element>& elements,
                            bool styled) const {
    float total = 0;
    for (std::size_t index = 0; index < elements.size(); ++index) {
      total += elements[index].width;
      if (index > 0) {
        total += GapBetween(elements[index - 1], elements[index], styled);
      }
    }
    return total;
  }

  [[nodiscard]] float RowHeight(const RowPlan& row) const {
    if (row.ad_status && UsesSmallAdBand()) {
      return LineHeight(metrics_, AdStatusFontSize());
    }
    if (!row.styled) {
      return style_->target;
    }
    const auto holds = [&row](ElementKind kind) {
      const auto is = [kind](const Element& element) {
        return element.kind == kind;
      };
      return std::ranges::any_of(row.start, is) ||
             std::ranges::any_of(row.end, is) ||
             (row.flex.has_value() && is(*row.flex));
    };
    if (holds(ElementKind::kControl)) {
      return Bar().box;
    }
    if (holds(ElementKind::kTime)) {
      return TimeFont() * kTimeLineHeight;
    }
    const auto& progress = view_model_->progress.style;
    return progress.has_value()
               ? static_cast<float>(progress->rest_height_px) * Bar().scale
               : style_->tight;
  }

  [[nodiscard]] float ElementWidth(ControlId id, const ControlView& control,
                                   bool styled) const {
    if (id == ControlId::kSeekBar) {
      return styled ? style_->target : style_->target * kProgressTargets;
    }
    if (styled && control.kind != ControlKind::kSlider &&
        !ShowsLabel(id, input_->viewport.width)) {
      return Bar().box;
    }
    return ControlWidth(control, *input_, *style_);
  }

  [[nodiscard]] std::vector<Element> Elements(
      const umbra::ui::LayoutItemView& item, bool styled,
      bool clock_in_progress_row) const {
    using umbra::theme::LayoutItemKind;
    std::vector<Element> elements;
    switch (item.kind) {
      case LayoutItemKind::kProgress:
      case LayoutItemKind::kSlot:
        for (const ControlId id : item.controls) {
          const ControlView* control = Placed(id);
          if (control == nullptr) {
            continue;
          }
          elements.push_back(
              ControlElement(id == ControlId::kSeekBar ? ElementKind::kSeek
                                                       : ElementKind::kControl,
                             control, ElementWidth(id, *control, styled)));
        }
        break;
      case LayoutItemKind::kTimePrimary:
      case LayoutItemKind::kTimeSecondary: {
        const auto& seek_bar = view_model_->seek_bar;
        if (seek_bar.live && !seek_bar.live_offset_us &&
            !clock_in_progress_row) {
          break;
        }
        const TimeSide side =
            layout_.combined_time || item.kind == LayoutItemKind::kTimePrimary
                ? TimeSide::kPrimary
                : TimeSide::kSecondary;
        const float width =
            has_clock_ ? ClockWidth(side, clock_in_progress_row) : 0.0F;
        if (width > 0) {
          elements.push_back(Element{.kind = ElementKind::kTime,
                                     .control = nullptr,
                                     .side = side,
                                     .width = width,
                                     .separator_width = 0,
                                     .after = 0});
        }
        break;
      }
      case LayoutItemKind::kSpacer:
        if (!item.grow) {
          elements.push_back(
              ControlElement(ElementKind::kSpace, nullptr, style_->small));
        }
        break;
      case LayoutItemKind::kTitle:
        break;
    }
    return elements;
  }

  void ReserveLiveClockSeparator(const std::vector<Element>& preceding,
                                 std::vector<Element>& next) const {
    if (!view_model_->seek_bar.live ||
        (!layout_.combined_time &&
         SplitsTime(view_model_->progress.time_mode)) ||
        preceding.empty() || preceding.back().control == nullptr ||
        preceding.back().control->id != ControlId::kLive || next.empty() ||
        next.front().kind != ElementKind::kTime) {
      return;
    }
    Element& clock = next.front();
    const std::string_view mark =
        SeparatorMark(view_model_->progress.time_separator);
    const float advance = input_->shaper->ShapeClock(mark).advance * TimeFont();
    clock.separator_width = advance + kLiveClockSeparatorMargin;
    clock.width += clock.separator_width;
  }

  [[nodiscard]] RowPlan PlanRow(const umbra::ui::LayoutRowView& row,
                                bool styled) const {
    using umbra::theme::LayoutItemKind;
    const bool grows = std::ranges::any_of(
        row.items, [](const auto& item) { return item.grow; });
    const bool clock_in_progress_row =
        std::ranges::any_of(row.items, [](const auto& item) {
          return item.kind == LayoutItemKind::kProgress;
        });
    RowPlan plan;
    plan.styled = styled;
    for (const umbra::ui::LayoutItemView& item : row.items) {
      std::vector<Element> elements =
          Elements(item, styled, clock_in_progress_row);
      const bool flexes =
          !plan.split &&
          (grows ? item.grow : item.kind == LayoutItemKind::kProgress);
      std::vector<Element>& side = plan.split ? plan.end : plan.start;
      if (!flexes) {
        ReserveLiveClockSeparator(side, elements);
        side.insert(side.end(), elements.begin(), elements.end());
        continue;
      }
      plan.split = true;
      if (item.kind == LayoutItemKind::kProgress && !elements.empty()) {
        plan.flex = elements.front();
      } else if (item.kind == LayoutItemKind::kSlot) {
        plan.start.insert(plan.start.end(), elements.begin(), elements.end());
      } else {
        plan.end.insert(plan.end.end(), elements.begin(), elements.end());
      }
    }
    return plan;
  }

  [[nodiscard]] RegionPlan Plan(
      const std::vector<umbra::ui::LayoutRegionView>& regions,
      std::string_view name) const {
    RegionPlan plan;
    plan.styled = spacing_.has_value() && InStyledRegion(name);
    for (const umbra::ui::LayoutRegionView& region : regions) {
      if (region.name != name) {
        continue;
      }
      plan.surface = region.surface;
      for (const umbra::ui::LayoutRowView& row : region.rows) {
        if (HoldsContent(row)) {
          plan.rows.push_back(PlanRow(row, plan.styled));
        }
      }
    }
    return plan;
  }

  void PlaceAdBand(RegionPlan& region) const {
    for (const ControlId id : view_model_->layout.ad_band) {
      const ControlView* control = Visible(id);
      if (control == nullptr) {
        continue;
      }
      if (region.rows.empty()) {
        RowPlan row;
        row.split = true;
        region.rows.push_back(std::move(row));
      }
      std::vector<Element>& side = id == ControlId::kSkipAd
                                       ? region.rows.back().end
                                       : region.rows.back().start;
      side.push_back(ControlElement(ElementKind::kControl, control,
                                    ControlWidth(*control, *input_, *style_)));
    }
    ReserveAdStatusRow(region);
  }

  void ReserveAdStatusRow(RegionPlan& region) const {
    const umbra::ui::ModesSection& modes = view_model_->modes;
    if (!modes.ad_active) {
      return;
    }
    std::erase_if(region.rows, [](const RowPlan& row) {
      return row.start.empty() && row.end.empty() && !row.flex.has_value();
    });
    if (ShowsAdCountdown(modes) ||
        ShowsAdPosition(modes, input_->viewport.width)) {
      RowPlan status;
      status.ad_status = true;
      region.rows.insert(region.rows.begin(), std::move(status));
    }
  }

  [[nodiscard]] bool UsesSmallAdBand() const {
    return view_model_->modes.ad_active &&
           input_->viewport.width < kSmallPlayerWidth;
  }

  [[nodiscard]] float AdStatusFontSize() const {
    return UsesSmallAdBand() ? kSmallAdFontSize : style_->font_body;
  }

  [[nodiscard]] float RowInset() const {
    if (view_model_->modes.ad_active &&
        input_->viewport.width < kMinimalPlayerWidth) {
      return std::min(style_->medium, static_cast<float>(kMinimalBarInset));
    }
    return UsesSmallAdBand()
               ? std::min(style_->medium, static_cast<float>(kSmallAdInset))
               : style_->medium;
  }

  [[nodiscard]] float BandPadding() const {
    if (view_model_->modes.ad_active &&
        input_->viewport.width < kMinimalPlayerWidth) {
      return std::min(style_->small, static_cast<float>(kMinimalAdPadding));
    }
    return UsesSmallAdBand()
               ? std::min(style_->small, static_cast<float>(kSmallAdPadding))
               : style_->small;
  }

  [[nodiscard]] float RowsHeight(const RegionPlan& region) const {
    float height = 0;
    for (const RowPlan& row : region.rows) {
      height += RowHeight(row);
    }
    if (region.styled && region.rows.size() > 1) {
      height += Bar().row_gap * static_cast<float>(region.rows.size() - 1);
    }
    return height;
  }

  [[nodiscard]] float TopPad(const RegionPlan& region, float pad) const {
    if (!region.styled) {
      return pad;
    }
    const auto surface = style_->surfaces.find(region.surface);
    return surface != style_->surfaces.end() &&
                   surface->second.kind == umbra::theme::SurfaceKind::kGlass
               ? Bar().glass_top
               : 0;
  }

  [[nodiscard]] float PaddedHeight(const RegionPlan& region, float pad) const {
    return region.rows.empty() ? 0.0F
                               : TopPad(region, pad) + RowsHeight(region) +
                                     (region.styled ? Bar().bottom : pad);
  }

  void AddSurface(const RegionPlan& region, Rect area, std::string_view name) {
    float radius = 0;
    if (region.styled && name == "bottom" && !area.Empty()) {
      const BarSpacing bar = Bar();
      area.x += bar.glass_side;
      area.width -= 2 * bar.glass_side;
      area.height -= bar.glass_bottom;
      radius = bar.glass_radius;
    }
    if (!region.surface.empty() && !area.Empty()) {
      layout_.surfaces.push_back(SurfaceArea{.area = area,
                                             .surface = region.surface,
                                             .region = name,
                                             .radius = radius});
    }
  }

  [[nodiscard]] static bool HoldsOnlyProgress(const RowPlan& row) {
    return row.flex.has_value() && row.start.empty() && row.end.empty();
  }

  void PlaceRows(const RegionPlan& region, float top, bool centred, bool flush,
                 std::string_view name) {
    region_ = name;
    for (std::size_t index = 0; index < region.rows.size(); ++index) {
      const RowPlan& row = region.rows[index];
      below_progress_ = index > 0 && HoldsOnlyProgress(region.rows[index - 1]);
      above_row_ = index + 1 < region.rows.size();
      between_rows_ = index > 0 && above_row_ && HoldsOnlyProgress(row);
      if (!row.ad_status) {
        PlaceRow(row, top, centred, flush);
      }
      top += RowHeight(row) + (region.styled ? Bar().row_gap : 0);
    }
  }

  [[nodiscard]] bool CentreFits(const RegionPlan& top, const RegionPlan& centre,
                                const RegionPlan& bottom,
                                const RegionPlan& edge) const {
    if (centre.rows.empty()) {
      return true;
    }
    const float above =
        top.rows.empty() ? 0.0F : style_->small + RowsHeight(top);
    const float below =
        (edge_overlay_ ? 0 : RowsHeight(edge)) +
        (bottom.rows.empty()
             ? 0.0F
             : RowsHeight(bottom) +
                   (bottom.styled ? Bar().bottom : BandPadding()));
    const float gap = (input_->viewport.height - RowsHeight(centre)) / 2;
    return gap >= std::max(above, below);
  }

  void FoldIntoBottom(RegionPlan& centre, RegionPlan& bottom) const {
    auto row = std::ranges::find_if(bottom.rows, [](const RowPlan& plan) {
      return !plan.start.empty() || !plan.end.empty();
    });
    if (row == bottom.rows.end()) {
      RowPlan added;
      added.split = true;
      added.styled = bottom.styled;
      row = bottom.rows.insert(bottom.rows.end(), std::move(added));
    }
    std::vector<Element> moved;
    for (const RowPlan& plan : centre.rows) {
      moved.insert(moved.end(), plan.start.begin(), plan.start.end());
      if (plan.flex.has_value()) {
        moved.push_back(*plan.flex);
      }
      moved.insert(moved.end(), plan.end.begin(), plan.end.end());
    }
    row->start.insert(row->start.begin(), moved.begin(), moved.end());
    centre.rows.clear();
    Wrap(bottom);
  }

  void PlaceRegions(const RegionPlan& top, const RegionPlan& centre,
                    const RegionPlan& bottom, const RegionPlan& edge) {
    const float width = input_->viewport.width;
    const float height = input_->viewport.height;
    const float edge_height = edge_overlay_ ? 0 : RowsHeight(edge);
    const float padding = BandPadding();
    const float bottom_height = PaddedHeight(bottom, padding);
    const float bottom_pad = TopPad(bottom, padding);
    const float bottom_y =
        std::max(height - edge_height - bottom_height, -bottom_pad);
    layout_.band = Rect{0, bottom_y, width, bottom_height + edge_height};
    const float inset = RowInset();
    const float status_y = bottom_y + (bottom.rows.empty() ? 0 : padding);
    RowPlan status;
    status.ad_status = true;
    PlaceAdElements(
        layout_, *input_, metrics_,
        Rect{inset, status_y, width - (2 * inset), RowHeight(status)},
        AdStatusFontSize());
    const Rect top_area{0, 0, width, PaddedHeight(top, style_->small)};
    const float centre_height = RowsHeight(centre);
    const Rect centre_area{0, (height - centre_height) / 2, width,
                           centre_height};
    AddSurface(top, top_area, "top");
    AddSurface(centre, centre_area, "centre");
    AddSurface(bottom, Rect{0, bottom_y, width, bottom_height}, "bottom");
    AddSurface(edge, Rect{0, height - edge_height, width, edge_height}, "edge");
    if (view_model_->modes.ad_active && bottom.surface.empty() &&
        edge.surface.empty() && !layout_.band.Empty()) {
      layout_.surfaces.push_back(
          SurfaceArea{.area = layout_.band, .surface = {}, .region = "bottom"});
    }
    for (const Rect& area : {top_area, centre_area}) {
      if (!area.Empty()) {
        layout_.areas.push_back(area);
      }
    }
    PlaceRows(top, style_->small, false, false, "top");
    PlaceRows(centre, centre_area.y, true, false, "centre");
    PlaceRows(bottom, bottom_y + bottom_pad, false, false, "bottom");
    PlaceRows(edge, height - RowsHeight(edge), false, true, "edge");
    if (spacing_.has_value()) {
      AddSeekArea();
    }
  }

  void AddSeekArea() {
    const auto seek = std::ranges::find(layout_.controls, ControlId::kSeekBar,
                                        &ControlLayout::id);
    if (seek != layout_.controls.end()) {
      layout_.areas.push_back(seek->hit);
    }
  }

  [[nodiscard]] float RowWidth(const RowPlan& row) const {
    const float gap = RowGap(row.styled);
    float width = Total(row.start, row.styled);
    if (!row.end.empty()) {
      width += Total(row.end, row.styled) + gap;
    }
    if (row.flex.has_value()) {
      width += row.flex->width + gap;
    }
    return width;
  }

  [[nodiscard]] bool Shrink(RowPlan& row, float budget) const {
    RowPlan narrowed = row;
    float excess = RowWidth(narrowed) - budget;
    for (std::vector<Element>* side : {&narrowed.start, &narrowed.end}) {
      for (Element& element : *side) {
        if (excess > 0 && element.control != nullptr &&
            element.control->kind == ControlKind::kSlider) {
          const float cut = std::min(excess, element.width - style_->target);
          element.width -= cut;
          excess -= cut;
        }
      }
    }
    if (excess > 0) {
      return false;
    }
    row = std::move(narrowed);
    return true;
  }

  void WrapControls(const RowPlan& row, float budget,
                    std::vector<RowPlan>& lines) const {
    RowPlan line;
    line.split = row.split;
    line.styled = row.styled;
    const auto add = [&](std::vector<Element> RowPlan::* side,
                         const Element& element) {
      RowPlan longer = line;
      (longer.*side).push_back(element);
      if (Shrink(longer, budget) || (line.start.empty() && line.end.empty())) {
        line = std::move(longer);
        return;
      }
      lines.push_back(std::move(line));
      line = RowPlan{};
      line.split = row.split;
      line.styled = row.styled;
      (line.*side).push_back(element);
    };
    for (const Element& element : row.start) {
      add(&RowPlan::start, element);
    }
    for (const Element& element : row.end) {
      add(&RowPlan::end, element);
    }
    lines.push_back(std::move(line));
  }

  void WrapRow(RowPlan row, float budget, std::vector<RowPlan>& lines) const {
    const bool alone = row.start.empty() && row.end.empty();
    const bool separate_live_seek =
        view_model_->seek_bar.live && ContentWidth() < kCompactPlayerWidth;
    if (alone || (!(separate_live_seek && row.flex.has_value()) &&
                  Shrink(row, budget))) {
      lines.push_back(std::move(row));
      return;
    }
    if (row.flex.has_value()) {
      RowPlan progress;
      progress.flex = row.flex;
      progress.split = true;
      progress.styled = row.styled;
      lines.push_back(std::move(progress));
      row.flex.reset();
      if (!layout_.combined_time &&
          SplitsTime(view_model_->progress.time_mode) && !row.end.empty() &&
          row.end.front().control != nullptr &&
          row.end.front().control->id == ControlId::kLive) {
        row.start.push_back(row.end.front());
        row.end.erase(row.end.begin());
      }
      if (Shrink(row, budget)) {
        lines.push_back(std::move(row));
        return;
      }
    }
    for (std::vector<Element>* side : {&row.end, &row.start}) {
      const auto removed = std::erase_if(*side, [](const Element& element) {
        return element.kind == ElementKind::kTime;
      });
      if (removed > 0 && Shrink(row, budget)) {
        lines.push_back(std::move(row));
        return;
      }
    }
    WrapControls(row, budget, lines);
  }

  void Wrap(RegionPlan& region) const {
    const float side = region.styled ? Bar().side : RowInset();
    const float budget = input_->viewport.width - (2 * side);
    std::vector<RowPlan> lines;
    for (RowPlan& row : region.rows) {
      WrapRow(std::move(row), budget, lines);
    }
    region.rows = std::move(lines);
  }

  Rect PlaceLiveClock(const Element& element, const Rect& hit) {
    if (element.separator_width == 0 || layout_.controls.empty() ||
        layout_.controls.back().id != ControlId::kLive) {
      return hit;
    }
    const ControlLayout& badge = layout_.controls.back();
    const Rect& box = edge_touch_ ? badge.badge : badge.hit;
    if (std::abs(box.Centre().y - hit.Centre().y) > kSameRowTolerance) {
      return hit;
    }
    TextBlock separator;
    separator.text = SeparatorMark(view_model_->progress.time_separator);
    separator.shaped = input_->shaper->ShapeClock(separator.text);
    separator.font_size = TimeFont();
    separator.origin = Point{
        hit.FromStart(0, separator.shaped.advance * separator.font_size, rtl_),
        BaselineIn(metrics_, separator.font_size, hit.y, hit.height)};
    layout_.live_clock_separator = std::move(separator);
    const float width = hit.width - element.separator_width;
    return Rect{hit.FromStart(element.separator_width, width, rtl_), hit.y,
                width, hit.height};
  }

  [[nodiscard]] Rect ButtonTarget(const Rect& place) const {
    const BarSpacing bar = Bar();
    const float across = place.width > bar.box ? 0 : bar.button_across;
    const float above = below_progress_ ? bar.row_reach : bar.button_above;
    return Rect{place.x - across, place.y - above, place.width + (2 * across),
                above + place.height + bar.button_below};
  }

  [[nodiscard]] Rect SeekTarget(const Rect& place, bool flush) const {
    const float height = std::max(style_->target, place.height);
    const float centred = place.Centre().y - (height / 2);
    const float below = above_row_ ? Bar().seek_reach
                                   : std::min(Bar().button_below, Bar().reach);
    return Rect{place.x,
                flush ? place.Bottom() - height
                      : std::min(centred, place.Bottom() + below - height),
                place.width, height};
  }

  [[nodiscard]] Rect SeekArea(const Rect& track, TrackGrowth growth) const {
    const auto& progress = view_model_->progress.style;
    const float awake =
        progress.has_value()
            ? static_cast<float>(progress->awake_height_px) * Bar().scale
            : 0;
    const float drawn = std::max(awake, track.height);
    const bool touch = Conditions(false).touch;
    const bool edge = growth == TrackGrowth::kFromEdge;
    float top = track.Centre().y - (drawn / 2);
    if (growth != TrackGrowth::kFromCentre) {
      top = track.Bottom() - drawn;
    }
    SeekReach reach = touch ? kTouchSeekReach : kPointerSeekReach;
    if (edge) {
      if (edge_touch_) {
        return Rect{track.x, track.y - kEdgeSeekReach, track.width,
                    track.height + kEdgeSeekReach};
      }
      reach.below = 0;
    } else if (touch && between_rows_) {
      reach = kSplitSeekReach;
    }
    return Rect{track.x, top - reach.above, track.width,
                reach.above + drawn + reach.below};
  }

  void PlaceStyledSeek(const Element& element, const Rect& place, bool flush) {
    RowPlan alone;
    alone.styled = true;
    alone.flex = element;
    const float height = RowHeight(alone);
    const Rect track{
        place.x,
        flush ? place.Bottom() - height : place.Centre().y - (height / 2),
        place.width, height};
    const TrackGrowth growth = flush ? TrackGrowth::kFromEdge : track_growth_;
    const bool television = view_model_->modes.layout == umbra::ui::Layout::kTv;
    ControlLayout placed = PlaceControl(
        *element.control,
        television ? SeekTarget(place, flush) : SeekArea(track, growth),
        *style_, rtl_);
    placed.track = track;
    placed.region = region_;
    placed.growth = growth;
    layout_.controls.push_back(std::move(placed));
  }

  Rect NoteSpeaker(const Element& element, Rect place) {
    if (element.control->id == ControlId::kMute) {
      place.width -= element.after;
      place.x += rtl_ ? element.after : 0.0F;
      volume_speaker_ = place;
      volume_after_ = element.after;
    }
    return place;
  }

  void SetStyledButtonTarget(ControlLayout& control, const Rect& place) const {
    const bool edge_touch = edge_touch_ && region_ == "bottom";
    if (control.id == ControlId::kHdr) {
      control.hit = WithReach(control.badge,
                              edge_touch ? kEdgeTouchBadge : kHdrBadgeReach);
    } else if (edge_touch && control.kind != ControlKind::kSlider) {
      control.hit = control.id == ControlId::kLive
                        ? WithReach(control.badge, kEdgeTouchBadge)
                        : WithReach(control.icon, kEdgeTouchButton);
    } else {
      control.hit = ButtonTarget(place);
    }
  }

  void PlaceClock(const Element& element, const Rect& place, bool styled) {
    const bool primary = element.side == TimeSide::kPrimary;
    const Rect clock = primary ? PlaceLiveClock(element, place) : place;
    (primary ? layout_.time_box : layout_.secondary_time_box) = clock;
    if (styled && edge_touch_ && region_ == "bottom") {
      const float height = TimeFont() * kTimeLineHeight;
      const Rect text{clock.x, clock.Centre().y - (height / 2), clock.width,
                      height};
      (primary ? layout_.time_touch : layout_.secondary_time_touch) =
          WithReach(text, kEdgeTouchClock);
    }
    (primary ? layout_.time_baseline : layout_.secondary_time_baseline) =
        BaselineIn(metrics_, TimeFont(), place.y, place.height);
    layout_.time_font_size = TimeFont();
    (primary ? layout_.time_region : layout_.secondary_time_region) = region_;
  }

  void PlaceElement(const Element& element, const Rect& whole, bool styled) {
    Rect place = whole;
    switch (element.kind) {
      case ElementKind::kControl:
        place = NoteSpeaker(element, whole);
        layout_.controls.push_back(
            PlaceAny(*element.control, place, *input_, *style_, metrics_));
        layout_.controls.back().region = region_;
        if (styled && IsButton(element)) {
          SetStyledButtonTarget(layout_.controls.back(), place);
        }
        break;
      case ElementKind::kSeek:
        layout_.controls.push_back(
            PlaceControl(*element.control, place, *style_, rtl_));
        layout_.controls.back().region = region_;
        break;
      case ElementKind::kTime:
        PlaceClock(element, place, styled);
        break;
      case ElementKind::kSpace:
        break;
    }
  }

  void PlaceSide(const std::vector<Element>& elements, const Rect& row,
                 float cursor, bool styled) {
    for (std::size_t index = 0; index < elements.size(); ++index) {
      const Element& element = elements[index];
      if (index > 0) {
        cursor += GapBetween(elements[index - 1], element, styled);
      }
      PlaceElement(element,
                   Rect{row.FromStart(cursor, element.width, rtl_), row.y,
                        element.width, row.height},
                   styled);
      cursor += element.width;
    }
  }

  [[nodiscard]] float SidePad(const RowPlan& plan, bool flush) const {
    const bool seek_only =
        plan.flex.has_value() && plan.start.empty() && plan.end.empty();
    if (plan.styled) {
      return flush && edge_overlay_ ? Bar().edge_inset : Bar().side;
    }
    return flush && seek_only ? 0.0F : RowInset();
  }

  void PlaceRow(const RowPlan& plan, float y, bool centred, bool flush) {
    const bool styled = plan.styled;
    track_growth_ = styled && plan.start.empty() && plan.end.empty()
                        ? TrackGrowth::kUpwards
                        : TrackGrowth::kFromCentre;
    const Rect row{0, y, input_->viewport.width, RowHeight(plan)};
    const float pad = SidePad(plan, flush);
    const float gap = RowGap(styled);
    const float right = row.width - pad;
    const std::vector<Element>& start = plan.start;
    const std::vector<Element>& end = plan.end;
    const float end_width = Total(end, styled);
    const float start_width = Total(start, styled);
    if (centred && !plan.split) {
      PlaceSide(start, row, (row.width - start_width) / 2, styled);
      return;
    }
    PlaceSide(start, row, pad, styled);
    if (plan.flex.has_value()) {
      const float from = pad + start_width + (start.empty() ? 0.0F : gap);
      const float to = right - end_width - (end.empty() ? 0.0F : gap);
      const float width = std::max(0.0F, to - from);
      const Rect place{row.FromStart(from, width, rtl_), row.y, width,
                       row.height};
      if (styled) {
        PlaceStyledSeek(*plan.flex, place, flush);
      } else {
        PlaceElement(*plan.flex, place, false);
        if (flush) {
          Rect& track = layout_.controls.back().track;
          track.y = row.Bottom() - track.height;
        }
      }
    }
    PlaceSide(end, row, right - end_width, styled);
    if (!plan.flex.has_value() && HoldsPlay(start)) {
      PlaceAdTrack(Rect{pad + start_width + gap, row.y,
                        right - end_width - (end.empty() ? 0.0F : gap) - pad -
                            start_width - gap,
                        row.height});
    }
  }

  [[nodiscard]] static bool HoldsPlay(const std::vector<Element>& elements) {
    return std::ranges::any_of(elements, [](const Element& element) {
      return element.control != nullptr &&
             element.control->id == ControlId::kPlayPause;
    });
  }

  void PlaceAdTrack(const Rect& space) {
    const std::optional<umbra::ui::AdPlayback>& ad = view_model_->seek_bar.ad;
    if (!view_model_->modes.ad_active || !ad.has_value()) {
      return;
    }
    const float font = TimeFont();
    const float clock =
        ad->duration_us.has_value()
            ? input_->shaper->ShapeClock(FormatClock(*ad->duration_us, false))
                      .advance *
                  font
            : 0.0F;
    const float taken = clock > 0 ? clock + Bar().gap : 0.0F;
    const float width = space.width - taken;
    if (width < kMinimumAdTrackWidth) {
      return;
    }
    const float height =
        view_model_->progress.style.has_value()
            ? static_cast<float>(view_model_->progress.style->rest_height_px)
            : style_->tight;
    layout_.ad_track = AdTrackLayout{
        .track = Rect{space.FromStart(taken, width, rtl_),
                      space.y + ((space.height - height) / 2), width, height},
        .clock =
            Rect{space.FromStart(0, clock, rtl_), space.y, clock, space.height},
        .font_size = font,
        .baseline = BaselineIn(metrics_, font, space.y, space.height),
        .rtl = rtl_};
  }

  const LayoutInput* input_;
  const Style* style_;
  const umbra::ui::ViewModel* view_model_;
  FontMetrics metrics_;
  bool rtl_;
  std::optional<VolumePlan> volume_plan_;
  Rect volume_speaker_;
  float volume_after_ = 0;
  std::string_view region_;
  bool below_progress_ = false;
  bool above_row_ = false;
  bool between_rows_ = false;
  std::optional<BarSpacing> spacing_;
  bool edge_overlay_ = false;
  bool edge_touch_ = false;
  TrackGrowth track_growth_ = TrackGrowth::kFromCentre;
  bool has_clock_ = false;
  Layout layout_;
};

float RestingCaptionHeight(std::int64_t captions_px,
                           const CaptionConditions& conditions, float width,
                           bool portrait) {
  const bool compact = !portrait && width < kCompactPlayerWidth;
  const bool in_line = conditions.rows == 1 && !conditions.edge;
  const bool wraps = in_line && conditions.live == LiveKind::kRewind;
  const auto height = [&conditions](const CaptionHeights& heights) {
    return conditions.glass ? heights.glass : heights.plain;
  };
  if (!portrait && width < kSmallPlayerWidth) {
    if (conditions.rows > 2) {
      return kSmallThreeRowCaptions;
    }
    return height(conditions.rows == 2 || wraps ? kSmallTwoRowCaptions
                                                : kSmallOneRowCaptions);
  }
  if (conditions.live == LiveKind::kFixed && !in_line) {
    return height(kFixedLiveCaptions);
  }
  if (wraps && (portrait || compact)) {
    return height(portrait ? kPortraitRewindCaptions : kCompactRewindCaptions);
  }
  if (compact && conditions.rows == 2 && conditions.glass) {
    return kCompactGlassRowCaptions;
  }
  return static_cast<float>(captions_px);
}

float CaptionLift(const CaptionConditions& conditions, float width,
                  bool portrait) {
  const bool live = conditions.live != LiveKind::kNone;
  float lift = 0;
  if (conditions.touch && conditions.edge && !conditions.tv) {
    lift += kEdgeTouchLift;
  }
  if (conditions.touch && portrait && live && !conditions.edge) {
    lift += kTouchPortraitLiveCaptionLift;
  }
  if (!portrait && width < kNarrowPlayerWidth && live && conditions.rows > 2) {
    lift += kNarrowLiveCaptionLift;
  }
  return lift;
}

std::optional<float> CaptionTextSize(float width, bool portrait) {
  if (!portrait && width < kNarrowPlayerWidth) {
    return kNarrowCaptionText;
  }
  if (!portrait && width < kSmallPlayerWidth) {
    return kSmallCaptionText;
  }
  if (portrait || width < kCompactPlayerWidth) {
    return kCompactCaptionText;
  }
  return std::nullopt;
}

}

const ControlLayout* Layout::Find(ControlId id) const {
  for (const ControlLayout& control : controls) {
    if (control.id == id) {
      return &control;
    }
  }
  return nullptr;
}

std::optional<ControlId> Layout::HitTest(Point point) const {
  if (MenuCoversChrome()) {
    return std::nullopt;
  }
  if (volume_hover.has_value()) {
    if (const ControlLayout* volume = Find(ControlId::kVolume);
        volume != nullptr && volume->hit.Contains(point)) {
      return volume->id;
    }
  }
  std::optional<ControlId> behind;
  for (const ControlLayout& control : controls) {
    if (!control.hit.Contains(point)) {
      continue;
    }
    if (control.id != ControlId::kSeekBar) {
      return control.id;
    }
    behind = control.id;
  }
  return TouchClockAt(point).has_value() ? std::nullopt : behind;
}

CardStyle CardStyleOf(std::string_view style) {
  if (style == kSheetStyle) {
    return CardStyle::kSheet;
  }
  if (style == kDrawerStyle) {
    return CardStyle::kDrawer;
  }
  return style == kListStyle ? CardStyle::kList : CardStyle::kPanel;
}

bool ThemedUpright(const LayoutInput& input) {
  return input.style != nullptr && !input.style->settings_menu.empty() &&
         input.viewport.width >= kMinimalPlayerWidth &&
         input.viewport.height > input.viewport.width;
}

bool Layout::OnUpNext(Point point) const {
  if (!up_next.has_value() || MenuCoversChrome() ||
      !up_next->card.Contains(point)) {
    return false;
  }
  if ((up_next->panel && !up_next->full_height) ||
      HitUpNext(point).has_value()) {
    return true;
  }
  if (volume_hover.has_value() && volume_hover->Contains(point)) {
    return false;
  }
  return std::ranges::none_of(controls, [point](const ControlLayout& control) {
    return control.hit.Contains(point);
  });
}

std::optional<ControlId> Layout::HitUpNext(Point point) const {
  if (!up_next.has_value() || MenuCoversChrome()) {
    return std::nullopt;
  }
  for (const ControlLayout& control : controls) {
    if ((control.id == ControlId::kUpNextPlay ||
         control.id == ControlId::kUpNextCancel) &&
        control.hit.Contains(point)) {
      return control.id;
    }
  }
  if (up_next->panel && up_next->art.Contains(point)) {
    return ControlId::kUpNextPlay;
  }
  return std::nullopt;
}

std::optional<float> TouchMenuInset(const LayoutInput& input) {
  const auto& modes = input.view_model->modes;
  const auto [width, height] = input.viewport;
  if (!modes.touch_input || modes.ad_active || height > width ||
      width >= static_cast<float>(modes.touch_menu_cover_below_px)) {
    return std::nullopt;
  }
  return std::min(height / 2.0F, static_cast<float>(modes.touch_menu_inset_px));
}

bool Layout::MenuCoversChrome() const {
  if (!menu.has_value()) {
    return false;
  }
  if (viewport_controls != ViewportControls::kWide) {
    return true;
  }
  if (!menu->look.has_value()) {
    return false;
  }
  const auto kind = menu->look->kind;
  return kind == MenuLookKind::kList ||
         (inset_touch_menu &&
          (kind == MenuLookKind::kPanel || kind == MenuLookKind::kSheet));
}

std::optional<TimeSide> Layout::HitClock(Point point) const {
  if (!clock_cycle) {
    return std::nullopt;
  }
  if (time_touch.has_value() || secondary_time_touch.has_value()) {
    return TouchClockAt(point);
  }
  if (time_box && time_box->Contains(point)) {
    return TimeSide::kPrimary;
  }
  if (secondary_time_box && secondary_time_box->Contains(point)) {
    return TimeSide::kSecondary;
  }
  return std::nullopt;
}

std::optional<TimeSide> Layout::TouchClockAt(Point point) const {
  if (!time_touch && !secondary_time_touch) {
    return std::nullopt;
  }
  const auto& primary = time_touch ? time_touch : time_box;
  const auto& secondary =
      secondary_time_touch ? secondary_time_touch : secondary_time_box;
  if (primary && primary->Contains(point)) {
    return TimeSide::kPrimary;
  }
  if (secondary && secondary->Contains(point)) {
    return TimeSide::kSecondary;
  }
  return std::nullopt;
}

bool Layout::IntersectsProviderReserved(const Rect& view) const {
  return !view.Intersected(provider_reserved).Empty();
}

double SliderFraction(const ControlLayout& control, float x) {
  if (control.track.width <= 0) {
    return 0;
  }
  const float offset =
      control.rtl ? control.track.Right() - x : x - control.track.x;
  return std::clamp(static_cast<double>(offset / control.track.width), 0.0,
                    1.0);
}

double SliderFraction(const ControlLayout& control, Point point) {
  if (!control.vertical) {
    return SliderFraction(control, point.x);
  }
  if (control.track.height <= 0) {
    return 0;
  }
  return std::clamp(static_cast<double>((control.track.Bottom() - point.y) /
                                        control.track.height),
                    0.0, 1.0);
}

std::string ClockText(const umbra::ui::SeekBarSection& seek_bar,
                      std::int64_t position_us,
                      const StringCatalogue& catalogue, bool reserve) {
  if (seek_bar.live) {
    return LiveClockText(seek_bar, position_us, catalogue, reserve);
  }
  const bool with_hours =
      seek_bar.duration_known && seek_bar.duration_us >= kMicrosecondsPerHour;
  const std::string elapsed = FormatClock(position_us, with_hours);
  const std::string total = FormatClock(
      seek_bar.duration_known ? seek_bar.duration_us : 0, with_hours);
  std::string text = absl::StrCat(elapsed, " / ", total);
  if (reserve) {
    ReserveDigits(text);
  }
  return text;
}

bool Layout::InBand(Point point) const {
  return band.Contains(point) || TouchClockAt(point).has_value() ||
         (volume_hover.has_value() && volume_hover->Contains(point)) ||
         std::ranges::any_of(
             areas, [point](const Rect& area) { return area.Contains(point); });
}

std::string TimeText(const umbra::ui::SeekBarSection& seek_bar,
                     umbra::ui::TimeMode mode, TimeSide side, bool combined,
                     std::int64_t position_us, const StringCatalogue& catalogue,
                     bool reserve, bool elapsed_only,
                     std::string_view separator) {
  const bool primary = side == TimeSide::kPrimary;
  if (seek_bar.live) {
    if (!combined && !seek_bar.live_offset_us.has_value() && !reserve) {
      return {};
    }
    return primary ? LiveClockText(seek_bar, position_us, catalogue, reserve)
                   : std::string();
  }
  const bool with_hours =
      seek_bar.duration_known && seek_bar.duration_us >= kMicrosecondsPerHour;
  const std::int64_t duration =
      seek_bar.duration_known ? seek_bar.duration_us : 0;
  if (elapsed_only) {
    return ElapsedOnlyText(primary, position_us, duration, with_hours, reserve);
  }
  const std::string elapsed = FormatClock(position_us, with_hours);
  const std::string total = FormatClock(duration, with_hours);
  const std::string remaining = absl::StrCat(
      "-", FormatClock(std::max<std::int64_t>(duration - position_us, 0),
                       with_hours));
  std::string text;
  switch (mode) {
    case umbra::ui::TimeMode::kElapsedTotal:
      text = primary ? absl::StrCat(elapsed, separator, total) : std::string();
      break;
    case umbra::ui::TimeMode::kElapsedRemaining:
      text =
          primary ? absl::StrCat(elapsed, separator, remaining) : std::string();
      break;
    case umbra::ui::TimeMode::kSplitTotal:
    case umbra::ui::TimeMode::kSplitRemaining: {
      const std::string& far_end =
          mode == umbra::ui::TimeMode::kSplitTotal ? total : remaining;
      if (!primary) {
        text = far_end;
      } else {
        text = combined ? absl::StrCat(elapsed, separator, far_end) : elapsed;
      }
      break;
    }
    case umbra::ui::TimeMode::kRemaining:
      text = primary ? remaining : std::string();
      break;
  }
  if (reserve) {
    ReserveDigits(text);
  }
  return text;
}

namespace {

ButtonReach ButtonReachFor(float reach, const BarConditions& conditions) {
  if (conditions.tv) {
    return ButtonReach{.above = reach, .across = reach, .below = reach};
  }
  const float base =
      conditions.touch ? std::max(reach, kTouchButtonReach) : reach;
  const ButtonReach& trim =
      conditions.touch ? kTouchReachTrim : kPointerReachTrim;
  return ButtonReach{.above = std::max(base - trim.above, 0.0F),
                     .across = std::max(base - trim.across, 0.0F),
                     .below = std::max(base - trim.below, 0.0F)};
}

}  // namespace

BarSpacing BarSpacingFor(const umbra::ui::ControlSpacing& spacing,
                         const BarConditions& conditions) {
  const auto pixels = [](std::int64_t value) {
    return static_cast<float>(value);
  };
  BarSpacing sizes;
  sizes.gap = pixels(spacing.gap_px);
  sizes.button_gap = pixels(spacing.button_gap_px);
  sizes.row_gap = pixels(spacing.row_gap_px);
  sizes.side = pixels(spacing.side_px);
  sizes.bottom = pixels(spacing.bottom_px);
  sizes.glass_top = kGlassBarTop;
  sizes.edge_inset = kEdgeTrackInset;
  const auto limit = [&sizes](const BarLimits& most) {
    sizes.gap = std::min(sizes.gap, most.gap);
    sizes.button_gap = std::min(sizes.button_gap, most.button_gap);
    sizes.side = std::min(sizes.side, most.side);
    sizes.bottom = std::min(sizes.bottom, most.bottom);
    sizes.text = most.text;
  };
  const float scale = conditions.tv ? kTvControlScale : 1.0F;
  const float width = conditions.viewport.width / scale;
  const bool portrait = conditions.viewport.height > conditions.viewport.width;
  const bool small = !portrait && width < kSmallBarWidth;
  const bool touch_edge = conditions.touch && conditions.edge && !conditions.tv;
  if (portrait) {
    sizes.gap = kPortraitBar.gap;
    sizes.button_gap = kPortraitBar.button_gap;
    sizes.side = kPortraitBar.side;
    sizes.bottom = kPortraitBar.bottom;
    sizes.edge_inset = kPortraitEdgeTrackInset;
  } else if (small) {
    limit(kSmallBar);
  } else if (width < kCompactBarWidth) {
    limit(kCompactBar);
  }
  if (small) {
    sizes.row_gap = std::round(sizes.row_gap * kSmallRowGapScale);
  } else if (conditions.touch) {
    sizes.row_gap = std::max(sizes.row_gap, kTouchRowGap);
  }
  if (conditions.touch) {
    sizes.button_gap = small ? kSmallTouchButtonGap
                             : std::max(sizes.button_gap, kTouchButtonGap);
  }
  const bool panel = conditions.glass != umbra::ui::ControlGlass::kFull;
  if (panel) {
    const GlassPanel& landscape = small ? kSmallGlassPanel : kWideGlassPanel;
    const GlassPanel& glass = portrait ? kPortraitGlassPanel : landscape;
    sizes.side = glass.side + glass.inline_side;
    sizes.bottom = glass.bottom + glass.block;
    sizes.glass_top = glass.block;
    sizes.glass_side = glass.side;
    sizes.glass_bottom = glass.bottom;
    sizes.glass_radius = glass.radius;
  }
  if (touch_edge) {
    sizes.bottom += kEdgeTouchLift;
  }
  sizes.box = kControlBox * scale;
  for (float* size :
       {&sizes.gap, &sizes.button_gap, &sizes.row_gap, &sizes.side,
        &sizes.bottom, &sizes.glass_top, &sizes.glass_side, &sizes.glass_bottom,
        &sizes.glass_radius}) {
    *size *= scale;
  }
  if (sizes.text.has_value()) {
    sizes.text = *sizes.text * scale;
  }
  sizes.edge_inset = conditions.fullscreen ? 0 : sizes.edge_inset * scale;
  sizes.reach = (conditions.target - sizes.box) / 2;
  const ButtonReach button =
      touch_edge ? kEdgeTouchButton : ButtonReachFor(sizes.reach, conditions);
  sizes.button_above = button.above;
  sizes.button_across = std::min(sizes.button_gap / 2, button.across);
  sizes.button_below = std::min(sizes.bottom, button.below);
  const float half_row = std::floor(sizes.row_gap / 2);
  sizes.row_reach =
      conditions.tv ? std::min(half_row, sizes.reach) : button.above;
  sizes.seek_reach = std::min(sizes.row_gap - half_row, sizes.reach);
  sizes.scale = scale;
  return sizes;
}

CaptionPlacement CaptionPlacementFor(std::int64_t captions_px,
                                     const CaptionConditions& conditions) {
  const float scale = conditions.tv ? kTvControlScale : 1.0F;
  const float width = conditions.viewport.width / scale;
  const bool portrait = conditions.viewport.height > conditions.viewport.width;
  const bool small = !portrait && width < kSmallPlayerWidth;
  const float resting =
      RestingCaptionHeight(captions_px, conditions, width, portrait);
  CaptionPlacement placement{
      .shown = resting + CaptionLift(conditions, width, portrait),
      .hidden = small && !conditions.touch ? kSmallCaptionRest : kCaptionRest,
      .card = resting + (small && conditions.touch && conditions.edge
                             ? kTouchEdgeCardLift
                             : 0),
      .text = CaptionTextSize(width, portrait)};
  if (placement.text.has_value()) {
    *placement.text *= scale;
  }
  placement.shown *= scale;
  placement.hidden *= scale;
  placement.card *= scale;
  return placement;
}

namespace {

void MoveNotice(NoticeLayout& notice, float amount) {
  notice.card.y += amount;
  notice.surface.y += amount;
  notice.icon.y += amount;
  notice.close.y += amount;
  notice.close_hit.y += amount;
  for (TextBlock& line : notice.lines) {
    line.origin.y += amount;
  }
  if (notice.code) {
    notice.code->origin.y += amount;
  }
}

std::optional<float> StatisticsControlsTop(const Layout& layout) {
  float top = layout.viewport.height;
  const auto include = [&](const Rect& box) {
    if (!box.Empty()) {
      top = std::min(top, box.y);
    }
  };
  for (const ControlLayout& control : layout.controls) {
    if (control.region == "top" || control.region == "centre" ||
        control.id == ControlId::kReplayCentre ||
        control.id == ControlId::kVolume) {
      continue;
    }
    include(control.id == ControlId::kSeekBar
                ? control.track
                : control.drawn.value_or(control.hit));
  }
  for (const auto* box :
       {&layout.time_box, &layout.secondary_time_box, &layout.minimal_track}) {
    if (box->has_value()) {
      include(**box);
    }
  }
  return top < layout.viewport.height ? std::optional<float>(top)
                                      : std::nullopt;
}

void PlaceStatistics(Layout& layout, const LayoutInput& input) {
  if (layout.error.has_value()) {
    return;
  }
  const auto& statistics = input.view_model->modes.statistics;
  layout.statistics_holding = statistics.has_value() && statistics->holding;
  const StatisticsInput placement{
      .viewport = input.viewport,
      .band = layout.band,
      .controls_top = statistics.has_value() && statistics->code.has_value() &&
                              input.view_model->modes.chrome_visible
                          ? StatisticsControlsTop(layout)
                          : std::nullopt,
      .view_model = input.view_model,
      .shaper = input.shaper,
      .catalogue = input.catalogue,
      .readings = input.statistics_readings,
      .seconds_back = input.statistics_seconds_back,
      .last_code = input.statistics_last_code,
      .scroll = input.statistics_scroll,
      .copied = input.statistics_copied,
      .touch = input.volume_touch,
      .surface = StatisticsSurfaceNamed(input.style->statistics.surface)};
  layout.statistics_code = PlaceStatisticsCode(placement);
  layout.statistics_panel = PlaceStatisticsPanel(placement);
  if (!layout.statistics_panel.has_value() || !layout.notice.has_value()) {
    return;
  }
  const Rect& panel = layout.statistics_panel->panel;
  if (layout.statistics_panel->small) {
    layout.notice.reset();
  } else if (!layout.notice->card.Intersected(panel).Empty()) {
    MoveNotice(*layout.notice,
               panel.Bottom() + kNoticeGap - layout.notice->card.y);
  }
}

}

Layout ComputeLayout(const LayoutInput& input) {
  Layout layout = Packer(input).Run();
  layout.touch_picture_play_pause =
      input.view_model->modes.touch_picture_play_pause;
  PlaceStatistics(layout, input);
  PlaceReconnect(layout, input);
  PlaceUpNext(layout, input);
  return layout;
}

ViewportControls ViewportControlsFor(Size viewport, bool spaced) {
  const float width = viewport.width;
  if (width < kMinimalPlayerWidth) {
    return ViewportControls::kMinimal;
  }
  if (spaced && viewport.height > width) {
    return ViewportControls::kUpright;
  }
  if (width < kNarrowPlayerWidth) {
    return ViewportControls::kNarrow;
  }
  if (width < kSmallPlayerWidth) {
    return ViewportControls::kSmall;
  }
  return width < kCompactPlayerWidth ? ViewportControls::kCompact
                                     : ViewportControls::kWide;
}

}
