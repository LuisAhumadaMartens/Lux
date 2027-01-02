#include "lux/desktop_ui/reconnect_layout.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>

#include "absl/strings/str_cat.h"
#include "lux/desktop_ui/compact_player.h"
#include "lux/desktop_ui/layout.h"
#include "lux/desktop_ui/notice_style.h"
#include "lux/desktop_ui/strings.h"
#include "lux/desktop_ui/style.h"
#include "lux/desktop_ui/text_blocks.h"
#include "lux/desktop_ui/text_shaper.h"
#include "umbra/ui/types.h"
#include "umbra/ui/view_model.h"

namespace lux::desktop_ui {
namespace {

struct ReconnectBox {
  float left = 0;
  float right = 0;
  float top = 0;
  float font = 0;
  float detail_font = 0;
  bool detail = false;
};

void Append(ReconnectLayout& status, const LayoutInput& input,
            const std::string& text, float font, float& top,
            const ReconnectBox& box, bool detail) {
  const float room = std::max(0.0F, box.right - box.left);
  const float line = font * kReconnectLeading;
  for (TextBlock& block :
       MakeWrappedBlocks(*input.shaper, *input.catalogue, text, font, room)) {
    const float advance = block.shaped.advance * block.font_size;
    block.origin = Point{box.left + ((room - advance) / 2),
                         BaselineIn(input.shaper->Metrics(), font, top, line)};
    top += line;
    if (detail) {
      status.detail.push_back(std::move(block));
    } else {
      status.text.push_back(std::move(block));
    }
  }
}

std::string AttemptText(const LayoutInput& input, std::int64_t attempt,
                        std::int64_t attempt_limit) {
  return input.catalogue->Resolve(
      "notice.attempt",
      {umbra::ui::TextArg{.name = "attempt", .value = attempt},
       umbra::ui::TextArg{.name = "attempts", .value = attempt_limit}});
}

bool PlaceReconnectBelowRing(const SpinnerLayout& ring,
                             const LayoutInput& input, float& top, float& font,
                             bool& detail) {
  const float width = input.viewport.width;
  const bool upright = input.viewport.height > width;
  top = ring.centre.y + (std::max(ring.ring_height, ring.disc) / 2) +
        ring.ring_gap;
  if (upright) {
    return false;
  }
  if (width < kNoticeCompactWidth) {
    font = kReconnectCompactFontSize;
  }
  if (width < kNoticeShortWidth) {
    detail = false;
  }
  if (width < kNoticeTinyWidth) {
    font = kReconnectTinyFontSize;
  }
  return width < kNoticeCompactWidth &&
         input.view_model->layout.glass != umbra::ui::ControlGlass::kFull;
}

}

void PlaceReconnect(Layout& layout, const LayoutInput& input) {
  const umbra::ui::ModesSection& modes = input.view_model->modes;
  if (!modes.reconnecting.has_value() || !layout.spinner.has_value()) {
    return;
  }
  const auto& reconnecting = *modes.reconnecting;
  const float width = input.viewport.width;
  const float height = input.viewport.height;
  const bool upright = height > width;
  const bool television = modes.layout == umbra::ui::Layout::kTv;
  const float scale = television ? kReconnectTelevisionScale : 1.0F;
  SpinnerLayout& spinner = *layout.spinner;

  ReconnectBox box{.left = kReconnectInset,
                   .right = width - kReconnectInset,
                   .top = (height / 2) + (kReconnectOffset * scale),
                   .font = kReconnectFontSize * scale,
                   .detail_font = kReconnectDetailFontSize * scale,
                   .detail = input.style->detailed};
  bool same_line = false;
  if (spinner.ring) {
    same_line =
        PlaceReconnectBelowRing(spinner, input, box.top, box.font, box.detail);
  } else if (!upright && width < kNoticeCompactWidth) {
    spinner.centre.y = (height / 2) - kReconnectCompactOffset;
    box.top = (height / 2) + kReconnectCompactOffset;
    box.font = kReconnectCompactFontSize;
  }
  if (!spinner.ring && !upright && width < kNoticeShortWidth) {
    spinner.centre.y = height * kReconnectShortSpinnerCentre;
    box.top = spinner.centre.y + kReconnectShortOffset;
    box.detail = false;
  }
  if (!spinner.ring && !upright && width < kNoticeTinyWidth) {
    box.font = kReconnectTinyFontSize;
    spinner.side = std::min(spinner.side, kReconnectTinySpinnerSize);
    spinner.radius = spinner.side / 2;
  }
  if (layout.statistics_panel.has_value()) {
    if (upright || width < kReconnectStatisticsWidth) {
      layout.spinner.reset();
      return;
    }
    spinner.centre.x = width * kReconnectStatisticsSpinnerCentre;
    box.left = width * kReconnectStatisticsTextCentre;
  }

  const bool compact =
      modes.compact_messages && IsNarrowLandscape(input.viewport);
  const bool in_bar = compact && modes.compact_reconnect_in_bar;
  if (compact) {
    box.top = spinner.centre.y + 20 + (spinner.disc > 0 ? 4 : 0);
    box.detail = false;
  }
  if (in_bar) {
    box.left = modes.rtl ? 78.0F : 56.0F;
    box.right = width - (modes.rtl ? 56.0F : 78.0F);
    box.font = 12;
    box.top = height - 22 - (box.font * 1.25F);
  }

  ReconnectLayout status;
  if (!compact && input.style->themed_reconnecting) {
    status.style = CardStyleOf(input.style->settings_menu);
    box.left += kNoticePaddingInline;
    box.right -= kNoticePaddingInline;
    box.top += kNoticePaddingBlock;
  }
  status.message = input.catalogue->Resolve("notice.reconnecting", {});
  float top = box.top;
  if (in_bar) {
    const float room = box.right - box.left;
    TextBlock block;
    block.text = status.message;
    block.font_size = box.font;
    block.shaped = ElideToWidth(*input.shaper, input.catalogue->Direction(),
                                block.text, block.font_size, room);
    const float x =
        modes.rtl ? box.right - block.shaped.advance * box.font : box.left;
    const float line = box.font * 1.25F;
    block.origin = {x,
                    BaselineIn(input.shaper->Metrics(), box.font, top, line)};
    status.text.push_back(std::move(block));
    top += line;
  } else if (same_line && box.detail) {
    status.message = absl::StrCat(
        status.message, " ",
        AttemptText(input, reconnecting.attempt, reconnecting.attempt_limit));
    Append(status, input, status.message, box.font, top, box, false);
    box.detail = false;
  } else {
    Append(status, input, status.message, box.font, top, box, false);
  }
  if (box.detail) {
    const std::string attempt =
        AttemptText(input, reconnecting.attempt, reconnecting.attempt_limit);
    Append(status, input, attempt, box.detail_font, top, box, true);
    status.message = absl::StrCat(status.message, " ", attempt);
  }
  status.bounds = Rect{box.left, box.top, std::max(0.0F, box.right - box.left),
                       top - box.top};
  if (status.style.has_value()) {
    float text_width = 0;
    for (const auto* lines : {&status.text, &status.detail}) {
      for (const TextBlock& line : *lines) {
        text_width = std::max(text_width, line.shaped.advance * line.font_size);
      }
    }
    status.surface = {
        status.bounds.Centre().x - (text_width / 2) - kNoticePaddingInline,
        box.top - kNoticePaddingBlock, text_width + (2 * kNoticePaddingInline),
        status.bounds.height + (2 * kNoticePaddingBlock)};
    status.bounds = status.surface;
  }
  layout.reconnecting = std::move(status);
}

}
