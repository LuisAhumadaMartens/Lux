#include "umbra/theme/font_sanitiser.h"

#include <opentype-sanitiser.h>
#include <ots-memory-stream.h>

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "absl/strings/str_cat.h"
#include "umbra/theme/font_sfnt.h"
#include "umbra/theme/theme_files.h"

namespace umbra::theme {
namespace {

constexpr std::array<std::string_view, 3> kHintingTables = {"fpgm", "prep",
                                                            "cvt "};
constexpr uint16_t kRestrictedEmbedding = 0x0002;
constexpr uint16_t kBitmapOnlyEmbedding = 0x0200;
constexpr size_t kMessageBytes = 256;

using VaListArgument =
    std::conditional_t<std::is_array_v<std::va_list>,
                       std::decay_t<std::va_list>, std::va_list&>;

bool IsHintingTable(uint32_t tag) {
  return tag == OTS_TAG('f', 'p', 'g', 'm') ||
         tag == OTS_TAG('p', 'r', 'e', 'p') ||
         tag == OTS_TAG('c', 'v', 't', ' ');
}

class Context : public ots::OTSContext {
 public:
  explicit Context(bool drop_hinting) : drop_hinting_(drop_hinting) {}

  void Message(int level, const char* format, ...) override {
    if (level != 0 || !message_.empty()) {
      return;
    }
    std::array<char, kMessageBytes> buffer{};
    std::va_list arguments{};
    va_start(static_cast<VaListArgument>(arguments), format);
    const int written = std::vsnprintf(buffer.data(), buffer.size(), format,
                                       static_cast<VaListArgument>(arguments));
    va_end(static_cast<VaListArgument>(arguments));
    if (written >= 0) {
      message_ = buffer.data();
    }
  }

  ots::TableAction GetTableAction(uint32_t tag) override {
    return drop_hinting_ && IsHintingTable(tag) ? ots::TABLE_ACTION_DROP
                                                : ots::TABLE_ACTION_DEFAULT;
  }

  [[nodiscard]] const std::string& message() const { return message_; }

 private:
  bool drop_hinting_;
  std::string message_;
};

FontOutcome Reject(std::string rule, std::string message) {
  return FontOutcome{.ok = false,
                     .bytes = {},
                     .rule = std::move(rule),
                     .message = std::move(message)};
}

std::optional<std::string> Rewrite(std::string_view input, bool drop_hinting,
                                   std::string& problem) {
  Context context(drop_hinting);
  ots::ExpandingMemoryStream stream(input.size() + 1024,
                                    kMaxFontUnpackedBytes * 2);
  const bool accepted = context.Process(
      &stream, reinterpret_cast<const uint8_t*>(input.data()), input.size());
  if (!accepted) {
    problem = context.message().empty()
                  ? std::string("the sanitiser rejected the font")
                  : context.message();
    return std::nullopt;
  }
  return std::string(static_cast<const char*>(stream.get()),
                     static_cast<size_t>(stream.Tell()));
}

class OpenTypeSanitiser final : public FontSanitiser {
 public:
  [[nodiscard]] FontOutcome Sanitise(std::string_view stored,
                                     FontMode mode) const override {
    if (stored.size() > kMaxFontFaceBytes) {
      return Reject("theme.font.size",
                    absl::StrCat("a face is at most ", kMaxFontFaceBytes,
                                 " bytes as stored, not ", stored.size()));
    }
    const std::optional<FontDirectory> directory = ReadFontDirectory(stored);
    if (!directory.has_value()) {
      return Reject("theme.font.format",
                    "a face is a TrueType, OpenType or WOFF2 font");
    }
    if (directory->unpacked_bytes > kMaxFontUnpackedBytes) {
      return Reject(
          "theme.font.unpacked",
          absl::StrCat("a face is at most ", kMaxFontUnpackedBytes,
                       " bytes unpacked, not ", directory->unpacked_bytes));
    }
    const bool pack = mode == FontMode::kPack;
    if (!pack) {
      for (const std::string& tag : directory->tags) {
        if (std::ranges::find(kHintingTables, tag) != kHintingTables.end()) {
          return Reject("theme.font.hinting",
                        absl::StrCat("the font has a ", tag,
                                     " table, which holds a hinting program"));
        }
      }
    }
    std::string problem;
    std::optional<std::string> sfnt = Rewrite(stored, pack, problem);
    if (!sfnt.has_value()) {
      return Reject("theme.font.sanitiser", problem);
    }
    if (std::optional<FontOutcome> failure = CheckOutput(*sfnt)) {
      return std::move(*failure);
    }
    const std::optional<bool> instructions = SfntHasGlyphInstructions(*sfnt);
    if (!instructions.has_value()) {
      return Reject("theme.font.sanitiser",
                    "the glyph outlines are unreadable");
    }
    if (*instructions) {
      if (!pack) {
        return Reject("theme.font.hinting",
                      "the glyphs carry hinting instructions");
      }
      std::optional<std::string> stripped = StripGlyphInstructions(*sfnt);
      if (!stripped.has_value()) {
        return Reject("theme.font.sanitiser",
                      "the glyph outlines are unreadable");
      }
      sfnt = Rewrite(*stripped, true, problem);
      if (!sfnt.has_value()) {
        return Reject("theme.font.sanitiser", problem);
      }
      if (std::optional<FontOutcome> failure = CheckOutput(*sfnt)) {
        return std::move(*failure);
      }
    }
    return FontOutcome{
        .ok = true, .bytes = std::move(*sfnt), .rule = {}, .message = {}};
  }

 private:
  static std::optional<FontOutcome> CheckOutput(std::string_view sfnt) {
    if (sfnt.size() > kMaxFontUnpackedBytes) {
      return Reject("theme.font.unpacked",
                    absl::StrCat("a face is at most ", kMaxFontUnpackedBytes,
                                 " bytes unpacked, not ", sfnt.size()));
    }
    const std::optional<uint16_t> glyphs = SfntGlyphCount(sfnt);
    if (!glyphs.has_value()) {
      return Reject("theme.font.sanitiser", "the font has no glyph count");
    }
    if (*glyphs > kMaxFontGlyphs) {
      return Reject("theme.font.glyphs",
                    absl::StrCat("a face has at most ", kMaxFontGlyphs,
                                 " glyphs, not ", *glyphs));
    }
    const std::optional<uint16_t> embedding = SfntEmbeddingFlags(sfnt);
    if (!embedding.has_value()) {
      return Reject("theme.font.sanitiser", "the font has no OS/2 table");
    }
    if ((*embedding & (kRestrictedEmbedding | kBitmapOnlyEmbedding)) != 0) {
      return Reject("theme.font.embedding",
                    "the font's OS/2 table forbids embedding");
    }
    return std::nullopt;
  }
};

}

std::unique_ptr<FontSanitiser> CreateOpenTypeSanitiser() {
  return std::make_unique<OpenTypeSanitiser>();
}

}
