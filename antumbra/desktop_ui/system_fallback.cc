#include "lux/desktop_ui/system_fallback.h"

#include <hb.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "lux/desktop_ui/font_face.h"
#include "lux/desktop_ui/text_shaper.h"
#include "penumbra/interface/shared_bytes.h"
#include "penumbra/interface/system_fonts.h"
#include "umbra/observability/log.h"

namespace lux::desktop_ui {
namespace {

constexpr std::size_t kMaxFaces = 32;
constexpr std::size_t kMaxQueries = 1024;
constexpr std::size_t kMaxMatches = 8192;
constexpr std::uint32_t kMaxCollectionFaces = 64;

struct BufferDeleter {
  void operator()(hb_buffer_t* buffer) const { hb_buffer_destroy(buffer); }
};

std::vector<FallbackCharacter> Decode(std::string_view utf8) {
  std::vector<FallbackCharacter> characters;
  if (utf8.empty() || !std::in_range<int>(utf8.size())) {
    return characters;
  }
  const std::unique_ptr<hb_buffer_t, BufferDeleter> buffer(hb_buffer_create());
  hb_buffer_add_utf8(buffer.get(), utf8.data(), static_cast<int>(utf8.size()),
                     0, static_cast<int>(utf8.size()));
  unsigned int count = 0;
  const hb_glyph_info_t* infos =
      hb_buffer_get_glyph_infos(buffer.get(), &count);
  if (infos == nullptr) {
    return characters;
  }
  characters.reserve(count);
  for (const hb_glyph_info_t& info : std::span(infos, count)) {
    characters.push_back(
        {.code_point = info.codepoint, .offset = info.cluster});
  }
  return characters;
}

bool IsInvisibleModifier(char32_t code_point) {
  constexpr char32_t kZeroWidthNonJoiner = 0x200C;
  constexpr char32_t kZeroWidthJoiner = 0x200D;
  constexpr char32_t kFirstVariationSelector = 0xFE00;
  constexpr char32_t kLastVariationSelector = 0xFE0F;
  constexpr char32_t kFirstSupplementSelector = 0xE0100;
  constexpr char32_t kLastSupplementSelector = 0xE01EF;
  return code_point == kZeroWidthNonJoiner || code_point == kZeroWidthJoiner ||
         (code_point >= kFirstVariationSelector &&
          code_point <= kLastVariationSelector) ||
         (code_point >= kFirstSupplementSelector &&
          code_point <= kLastSupplementSelector);
}

bool IsCombiningMark(char32_t code_point) {
  const hb_unicode_general_category_t category =
      hb_unicode_general_category(hb_unicode_funcs_get_default(), code_point);
  return category == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK ||
         category == HB_UNICODE_GENERAL_CATEGORY_SPACING_MARK ||
         category == HB_UNICODE_GENERAL_CATEGORY_ENCLOSING_MARK;
}

}

std::string_view ScriptLanguageOf(std::string_view utf8) {
  for (const FallbackCharacter& character : Decode(utf8)) {
    const hb_script_t script =
        hb_unicode_script(hb_unicode_funcs_get_default(), character.code_point);
    if (script == HB_SCRIPT_HIRAGANA || script == HB_SCRIPT_KATAKANA) {
      return "ja";
    }
    if (script == HB_SCRIPT_HANGUL) {
      return "ko";
    }
  }
  return {};
}

std::optional<penumbra::GenericFontFamily> CssGenericFamily(
    std::string_view list) {
  std::size_t begin = 0;
  char quote = 0;
  for (std::size_t index = 0; index <= list.size(); ++index) {
    const char character = index < list.size() ? list[index] : ',';
    if (quote != 0) {
      if (character == '\\') {
        ++index;
      } else if (character == quote) {
        quote = 0;
      }
    } else if (character == '"' || character == '\'') {
      quote = character;
    } else if (character == ',') {
      const std::string_view name =
          absl::StripAsciiWhitespace(list.substr(begin, index - begin));
      begin = index + 1;
      if (absl::EqualsIgnoreCase(name, "monospace")) {
        return penumbra::GenericFontFamily::kMonospace;
      }
      if (absl::EqualsIgnoreCase(name, "serif")) {
        return penumbra::GenericFontFamily::kSerif;
      }
      if (absl::EqualsIgnoreCase(name, "sans-serif")) {
        return penumbra::GenericFontFamily::kSansSerif;
      }
    }
  }
  return std::nullopt;
}

struct SystemFallback::Face {
  std::size_t id = 0;
  penumbra::SharedBytes data;
  std::unique_ptr<FontFace> rasteriser;
  std::unique_ptr<TextShaper> shaper;
};

SystemFallback::SystemFallback(
    std::shared_ptr<const penumbra::SystemFontProvider> provider)
    : provider_(std::move(provider)) {}

SystemFallback::~SystemFallback() = default;

const FontFace* SystemFallback::Find(std::size_t face_id) const {
  if (face_id < kFirstFallbackFaceId ||
      face_id - kFirstFallbackFaceId >= faces_.size()) {
    return nullptr;
  }
  return faces_[face_id - kFirstFallbackFaceId]->rasteriser.get();
}

const SystemFallback::Face* SystemFallback::Open(
    const penumbra::SystemFont& font) const {
  FaceKey key{font.data.data(), font.face_index, font.postscript_name};
  if (const auto found = opened_.find(key); found != opened_.end()) {
    return found->second;
  }
  if (faces_.size() >= kMaxFaces) {
    return nullptr;
  }
  std::unique_ptr<FontFace> rasteriser;
  std::uint32_t index = font.face_index;
  if (font.postscript_name.empty()) {
    if (auto face = FontFace::Create(font.data.span(), index); face.ok()) {
      rasteriser = *std::move(face);
    }
  } else {
    for (index = 0; index < kMaxCollectionFaces; ++index) {
      auto face = FontFace::Create(font.data.span(), index);
      if (!face.ok()) {
        break;
      }
      if ((*face)->PostScriptName() == font.postscript_name) {
        rasteriser = *std::move(face);
        break;
      }
    }
  }
  const Face* opened = nullptr;
  if (rasteriser != nullptr && rasteriser->Scalable()) {
    auto shaper =
        TextShaper::Create(font.data.span(), index, {.tabular_numbers = false});
    if (shaper.ok()) {
      faces_.push_back(std::make_unique<Face>(
          Face{.id = kFirstFallbackFaceId + faces_.size(),
               .data = font.data,
               .rasteriser = std::move(rasteriser),
               .shaper = *std::move(shaper)}));
      opened = faces_.back().get();
    }
  }
  if (opened == nullptr) {
    LUX_LOG(kText, kWarning) << "A system fallback font could not be opened";
  }
  opened_.emplace(std::move(key), opened);
  return opened;
}

const SystemFallback::Face* SystemFallback::GenericFace(
    penumbra::GenericFontFamily family) const {
  if (const auto found = generics_.find(family); found != generics_.end()) {
    return found->second;
  }
  const Face* match = nullptr;
  for (const penumbra::SystemFont& font : provider_->FindGenericFonts(family)) {
    match = Open(font);
    if (match != nullptr) {
      break;
    }
  }
  if (match == nullptr) {
    LUX_LOG(kText, kWarning) << "No system face for a generic caption font "
                                "family; using the configured font stack";
  }
  generics_.emplace(family, match);
  return match;
}

std::optional<ShapedText> SystemFallback::ShapeGeneric(
    penumbra::GenericFontFamily family, std::string_view utf8,
    TextDirection direction, std::string_view language,
    const TextShaper& missing) const {
  const Face* face = GenericFace(family);
  if (face == nullptr) {
    return std::nullopt;
  }
  ShapedText shaped =
      face->shaper->ShapeWithoutFallback(utf8, direction, language);
  if (shaped.glyphs.empty()) {
    return std::nullopt;
  }
  bool incomplete = false;
  for (ShapedGlyph& glyph : shaped.glyphs) {
    glyph.face_id = face->id;
    incomplete = incomplete || glyph.glyph == 0;
  }
  if (!incomplete) {
    return shaped;
  }
  return ReplaceMissingGlyphs(
      shaped, utf8,
      [&missing, language](std::string_view piece, TextDirection flow) {
        return missing.Shape(piece, flow, language);
      },
      0);
}

const SystemFallback::Face* SystemFallback::FaceFor(
    char32_t code_point, const std::string& language) const {
  const std::pair<char32_t, std::string> key{code_point, language};
  if (const auto found = matches_.find(key); found != matches_.end()) {
    return found->second;
  }
  std::vector<const Face*>& selected = selected_[language];
  const Face* match = nullptr;
  const auto loaded = std::ranges::find_if(selected, [code_point](auto* face) {
    return face->shaper->HasGlyph(code_point);
  });
  if (loaded != selected.end()) {
    match = *loaded;
  } else if (queries_ < kMaxQueries) {
    ++queries_;
    for (const penumbra::SystemFont& font :
         provider_->FindFallbackFonts(code_point, language)) {
      const Face* face = Open(font);
      if (face != nullptr && face->shaper->HasGlyph(code_point)) {
        match = face;
        selected.push_back(face);
        break;
      }
    }
  }
  if (matches_.size() >= kMaxMatches) {
    matches_.clear();
  }
  matches_.emplace(key, match);
  return match;
}

std::vector<SystemFallback::Segment> SystemFallback::Split(
    std::span<const FallbackCharacter> characters,
    const std::string& language) const {
  std::vector<Segment> segments;
  for (const FallbackCharacter& character : characters) {
    if (!segments.empty()) {
      const Face* previous = segments.back().face;
      if (IsInvisibleModifier(character.code_point) ||
          (IsCombiningMark(character.code_point) && previous != nullptr &&
           previous->shaper->HasGlyph(character.code_point))) {
        continue;
      }
    }
    const Face* face = FaceFor(character.code_point, language);
    if (segments.empty() || segments.back().face != face) {
      segments.push_back({.begin = character.offset, .face = face});
    }
  }
  return segments;
}

ShapedText SystemFallback::Shape(std::string_view utf8, TextDirection direction,
                                 std::string_view language,
                                 const TextShaper& missing) const {
  const std::vector<FallbackCharacter> characters = Decode(utf8);
  const std::vector<Segment> segments =
      Split(characters, std::string(language));
  ShapedText result;
  result.direction = direction == TextDirection::kAuto
                         ? TextDirection::kLeftToRight
                         : direction;
  const std::size_t count = segments.size();
  for (std::size_t position = 0; position < count; ++position) {
    const std::size_t index = direction == TextDirection::kRightToLeft
                                  ? count - 1 - position
                                  : position;
    const Segment& segment = segments[index];
    const std::size_t end =
        index + 1 < count ? segments[index + 1].begin : utf8.size();
    const std::string_view piece =
        utf8.substr(segment.begin, end - segment.begin);
    ShapedText shaped =
        segment.face == nullptr
            ? missing.ShapeWithoutFallback(piece, direction, language)
            : segment.face->shaper->ShapeWithoutFallback(piece, direction,
                                                         language);
    for (ShapedGlyph& glyph : shaped.glyphs) {
      glyph.cluster += static_cast<std::uint32_t>(segment.begin);
      if (segment.face != nullptr) {
        glyph.face_id = segment.face->id;
      }
      result.glyphs.push_back(glyph);
    }
    result.advance += shaped.advance;
    if (direction == TextDirection::kAuto && position == 0) {
      result.direction = shaped.direction;
    }
  }
  return result;
}

}
