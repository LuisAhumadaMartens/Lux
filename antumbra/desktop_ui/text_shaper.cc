#include "lux/desktop_ui/text_shaper.h"

#include <hb-ot.h>
#include <hb.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "lux/desktop_ui/system_fallback.h"

namespace lux::desktop_ui {
namespace {

struct BufferDeleter {
  void operator()(hb_buffer_t* buffer) const { hb_buffer_destroy(buffer); }
};

float MeasureDigitCell(const TextShaper& shaper) {
  constexpr std::string_view kDigits = "0123456789";
  const ShapedText shaped = shaper.Shape(kDigits, TextDirection::kLeftToRight);
  if (shaped.glyphs.size() != kDigits.size()) {
    return 0;
  }
  float widest = 0;
  for (const ShapedGlyph& glyph : shaped.glyphs) {
    if (glyph.glyph == 0) {
      return 0;
    }
    widest = std::max(widest, glyph.x_advance);
  }
  return widest;
}

}

struct TextShaper::Handles {
  Handles() = default;
  ~Handles() {
    if (font != nullptr) {
      hb_font_destroy(font);
    }
    if (face != nullptr) {
      hb_face_destroy(face);
    }
    if (blob != nullptr) {
      hb_blob_destroy(blob);
    }
  }
  Handles(const Handles&) = delete;
  Handles& operator=(const Handles&) = delete;

  hb_blob_t* blob = nullptr;
  hb_face_t* face = nullptr;
  hb_font_t* font = nullptr;
  float units_per_em = 1;
  float digit_cell = 0;
  bool tabular_numbers = true;
};

absl::StatusOr<std::unique_ptr<TextShaper>> TextShaper::Create(
    std::span<const std::uint8_t> data, std::size_t index,
    const TextShaperOptions& options) {
  if (data.empty() || !std::in_range<unsigned int>(data.size()) ||
      !std::in_range<unsigned int>(index)) {
    return absl::InvalidArgumentError("Invalid font size or face index");
  }
  auto handles = std::make_unique<Handles>();
  handles->blob = hb_blob_create(reinterpret_cast<const char*>(data.data()),
                                 static_cast<unsigned int>(data.size()),
                                 HB_MEMORY_MODE_READONLY, nullptr, nullptr);
  handles->face =
      hb_face_create(handles->blob, static_cast<unsigned int>(index));
  const unsigned int units = hb_face_get_upem(handles->face);
  if (units == 0 || hb_face_get_glyph_count(handles->face) == 0) {
    return absl::InvalidArgumentError("HarfBuzz could not read the font");
  }
  handles->units_per_em = static_cast<float>(units);
  handles->tabular_numbers = options.tabular_numbers;
  handles->font = hb_font_create(handles->face);
  if (handles->font == hb_font_get_empty()) {
    return absl::ResourceExhaustedError("HarfBuzz could not allocate the font");
  }
  hb_ot_font_set_funcs(handles->font);
  hb_font_set_scale(handles->font, static_cast<int>(units),
                    static_cast<int>(units));
  std::unique_ptr<TextShaper> shaper(new TextShaper(std::move(handles)));
  shaper->handles_->digit_cell = MeasureDigitCell(*shaper);
  return shaper;
}

TextShaper::TextShaper(std::unique_ptr<Handles> handles)
    : handles_(std::move(handles)) {}

TextShaper::~TextShaper() = default;

ShapedText TextShaper::Shape(std::string_view utf8, TextDirection direction,
                             std::string_view language) const {
  ShapedText shaped = ShapeWithoutFallback(utf8, direction, language);
  if (std::ranges::none_of(shaped.glyphs, [](const ShapedGlyph& glyph) {
        return glyph.glyph == 0;
      })) {
    return shaped;
  }
  if (language.empty()) {
    language = ScriptLanguageOf(utf8);
  }
  if (fallback_ != nullptr) {
    return ReplaceMissingGlyphs(
        shaped, utf8,
        [this, language](std::string_view text, TextDirection flow) {
          return fallback_->Shape(text, flow, language);
        },
        fallback_face_id_);
  }
  if (system_fallback_ != nullptr) {
    return ReplaceMissingGlyphs(
        shaped, utf8,
        [this, language](std::string_view text, TextDirection flow) {
          return system_fallback_->Shape(text, flow, language, *this);
        },
        0);
  }
  return shaped;
}

bool TextShaper::HasGlyph(char32_t code_point) const {
  hb_codepoint_t glyph = 0;
  return hb_font_get_nominal_glyph(handles_->font, code_point, &glyph) != 0;
}

void TextShaper::SetSystemFallback(
    std::shared_ptr<const SystemFallback> fallback) {
  system_fallback_ = std::move(fallback);
}

void TextShaper::SetFallback(std::shared_ptr<const TextShaper> fallback,
                             std::size_t face_id) {
  fallback_ = std::move(fallback);
  fallback_face_id_ = face_id;
}

float TextShaper::DigitCell() const {
  if (handles_->digit_cell <= 0 && fallback_ != nullptr) {
    return fallback_->DigitCell();
  }
  return handles_->digit_cell;
}

ShapedText TextShaper::ShapeClock(std::string_view utf8) const {
  ShapedText shaped = Shape(utf8, TextDirection::kLeftToRight);
  const float cell = DigitCell();
  if (cell <= 0) {
    return shaped;
  }
  shaped.advance = 0;
  for (ShapedGlyph& glyph : shaped.glyphs) {
    const bool digit = glyph.cluster < utf8.size() &&
                       utf8[glyph.cluster] >= '0' && utf8[glyph.cluster] <= '9';
    if (digit) {
      glyph.x_offset += (cell - glyph.x_advance) / 2;
      glyph.x_advance = cell;
    }
    shaped.advance += glyph.x_advance;
  }
  return shaped;
}

ShapedText TextShaper::ShapeWithoutFallback(std::string_view utf8,
                                            TextDirection direction,
                                            std::string_view language) const {
  ShapedText result;
  if (direction == TextDirection::kRightToLeft ||
      direction == TextDirection::kTopToBottom) {
    result.direction = direction;
  }
  if (utf8.empty() || !std::in_range<int>(utf8.size())) {
    return result;
  }
  const std::unique_ptr<hb_buffer_t, BufferDeleter> buffer(hb_buffer_create());
  hb_buffer_add_utf8(buffer.get(), utf8.data(), static_cast<int>(utf8.size()),
                     0, static_cast<int>(utf8.size()));
  const bool vertical = direction == TextDirection::kTopToBottom;
  if (direction != TextDirection::kAuto) {
    hb_direction_t requested = HB_DIRECTION_LTR;
    if (vertical) {
      requested = HB_DIRECTION_TTB;
    } else if (direction == TextDirection::kRightToLeft) {
      requested = HB_DIRECTION_RTL;
    }
    hb_buffer_set_direction(buffer.get(), requested);
  }
  const std::string_view tag = language.empty() ? "en" : language;
  hb_buffer_set_language(
      buffer.get(),
      hb_language_from_string(tag.data(), static_cast<int>(tag.size())));
  hb_buffer_guess_segment_properties(buffer.get());
  if (vertical) {
    result.direction = TextDirection::kTopToBottom;
  } else {
    result.direction = hb_buffer_get_direction(buffer.get()) == HB_DIRECTION_RTL
                           ? TextDirection::kRightToLeft
                           : TextDirection::kLeftToRight;
  }
  if (hb_buffer_get_script(buffer.get()) == HB_SCRIPT_INVALID) {
    hb_buffer_set_script(buffer.get(), HB_SCRIPT_LATIN);
  }
  hb_feature_t tabular_numbers{};
  hb_feature_from_string("tnum", -1, &tabular_numbers);
  constexpr std::array<const char*, 2> kShapers{"ot", nullptr};
  if (hb_buffer_allocation_successful(buffer.get()) == 0 ||
      hb_shape_full(handles_->font, buffer.get(), &tabular_numbers,
                    handles_->tabular_numbers ? 1U : 0U,
                    kShapers.data()) == 0 ||
      hb_buffer_allocation_successful(buffer.get()) == 0) {
    return result;
  }
  unsigned int count = 0;
  const hb_glyph_info_t* infos =
      hb_buffer_get_glyph_infos(buffer.get(), &count);
  constexpr std::uint64_t kGlyphsPerInputByte = 16;
  constexpr std::uint64_t kExtraGlyphs = 32;
  constexpr std::uint64_t kMaxExtraGlyphs = 1024;
  const auto glyph_limit =
      std::min((kGlyphsPerInputByte * utf8.size()) + kExtraGlyphs,
               utf8.size() + kMaxExtraGlyphs);
  if (infos == nullptr || count == 0 || count > glyph_limit) {
    return result;
  }
  unsigned int position_count = 0;
  const hb_glyph_position_t* positions =
      hb_buffer_get_glyph_positions(buffer.get(), &position_count);
  if (positions == nullptr || position_count != count ||
      hb_buffer_allocation_successful(buffer.get()) == 0) {
    return result;
  }
  const std::span<const hb_glyph_info_t> info_span(infos, count);
  const std::span<const hb_glyph_position_t> position_span(positions, count);
  const float scale = 1.0F / handles_->units_per_em;
  result.glyphs.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    ShapedGlyph glyph;
    glyph.glyph = info_span[index].codepoint;
    glyph.cluster = info_span[index].cluster;
    glyph.x_offset = static_cast<float>(position_span[index].x_offset) * scale;
    glyph.y_offset = static_cast<float>(position_span[index].y_offset) * scale;
    if (vertical) {
      glyph.y_advance =
          -static_cast<float>(position_span[index].y_advance) * scale;
      result.advance += glyph.y_advance;
    } else {
      glyph.x_advance =
          static_cast<float>(position_span[index].x_advance) * scale;
      result.advance += glyph.x_advance;
    }
    result.glyphs.push_back(glyph);
  }
  return result;
}

FontMetrics TextShaper::Metrics() const {
  hb_font_extents_t extents{};
  hb_font_get_h_extents(handles_->font, &extents);
  const float scale = 1.0F / handles_->units_per_em;
  FontMetrics metrics;
  metrics.ascent = static_cast<float>(extents.ascender) * scale;
  metrics.descent = -static_cast<float>(extents.descender) * scale;
  metrics.line_gap = static_cast<float>(extents.line_gap) * scale;
  return metrics;
}

ShapedText ReplaceMissingGlyphs(const ShapedText& shaped, std::string_view text,
                                ShapeMissingText fallback,
                                std::size_t fallback_face_id) {
  ShapedText result;
  result.direction = shaped.direction;
  std::span<const ShapedGlyph> remaining(shaped.glyphs);
  std::size_t previous = text.size();
  std::size_t missing_start = text.size();
  std::size_t missing_end = 0;
  const auto append_missing = [&] {
    if (missing_start >= missing_end) {
      return;
    }
    const ShapedText substitute =
        fallback(text.substr(missing_start, missing_end - missing_start),
                 shaped.direction);
    for (auto glyph : substitute.glyphs) {
      glyph.cluster += static_cast<std::uint32_t>(missing_start);
      if (glyph.face_id == 0) {
        glyph.face_id = fallback_face_id;
      }
      result.glyphs.push_back(glyph);
    }
    result.advance += substitute.advance;
    missing_start = text.size();
    missing_end = 0;
  };
  while (!remaining.empty()) {
    const auto cluster = remaining.front().cluster;
    const auto end =
        std::ranges::find_if(remaining, [cluster](const ShapedGlyph& glyph) {
          return glyph.cluster != cluster;
        });
    const auto group =
        remaining.first(static_cast<std::size_t>(end - remaining.begin()));
    remaining = remaining.subspan(group.size());
    if (std::ranges::any_of(
            group, [](const ShapedGlyph& glyph) { return glyph.glyph == 0; })) {
      const auto next =
          remaining.empty() ? text.size() : remaining.front().cluster;
      const auto limit =
          shaped.direction == TextDirection::kRightToLeft ? previous : next;
      missing_start =
          std::min(missing_start, static_cast<std::size_t>(cluster));
      missing_end = std::max(missing_end, limit);
    } else {
      append_missing();
      for (const auto& glyph : group) {
        result.advance += glyph.x_advance + glyph.y_advance;
        result.glyphs.push_back(glyph);
      }
    }
    previous = cluster;
  }
  append_missing();
  return result;
}

}
