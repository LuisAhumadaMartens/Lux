#include "umbra/player/multibyte_encoding.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "penumbra/interface/subtitle_charset.h"

namespace umbra::player::internal {
namespace {

using penumbra::SubtitleCharset;
using penumbra::SubtitleCharsetConverter;

constexpr size_t kProbeBytes = 4096;
constexpr std::u32string_view kCommonHan =
    U"的一是了我你他她它不人在有这這那们們来來去要到说說和就也"
    U"都子上中下时時能会會对對生出看好地得里裡过過天分想还還用"
    U"没沒着著么麼把做成只所话話多样樣事现現家学學后後当當开開"
    U"见見心前面又方国國年日月本今明気語私何行間大新長同友先手"
    U"世少小水山知言思入次回駅車電界文字影电幕再欢迎謝谢請请爱"
    U"愛";

std::string_view Sample(std::string_view bytes, SubtitleCharset encoding,
                        bool* four_byte) {
  size_t pos = 0;
  while (pos < bytes.size() && pos < kProbeBytes) {
    const auto lead = static_cast<uint8_t>(bytes[pos]);
    size_t length = 1;
    if (lead >= 0x81U && lead <= 0xfeU) {
      if (encoding == SubtitleCharset::kGb18030) {
        const bool digit = pos + 1U < bytes.size() && bytes[pos + 1U] >= '0' &&
                           bytes[pos + 1U] <= '9';
        length = digit ? 4U : 2U;
        *four_byte |= digit;
      } else if (lead <= 0x9fU || lead >= 0xe0U) {
        length = 2U;
      }
    }
    pos += length;
  }
  return bytes.substr(0, pos);
}

char32_t ReadScalar(std::string_view utf8, size_t* pos) {
  const auto lead = static_cast<uint8_t>(utf8[*pos]);
  ++*pos;
  if (lead < 0x80U) {
    return lead;
  }
  char32_t value = lead & 0x07U;
  if (lead < 0xf0U) {
    value = lead < 0xe0U ? lead & 0x1fU : lead & 0x0fU;
  }
  while (*pos < utf8.size()) {
    const auto next = static_cast<uint8_t>(utf8[*pos]);
    if ((next & 0xc0U) != 0x80U) {
      break;
    }
    value = (value << 6U) | (next & 0x3fU);
    ++*pos;
  }
  return value;
}

bool IsKana(char32_t scalar) {
  return (scalar >= 0x3041U && scalar <= 0x3096U) ||
         (scalar >= 0x30a1U && scalar <= 0x30faU);
}

double Score(const SubtitleCharsetConverter& converter, std::string_view bytes,
             SubtitleCharset encoding) {
  bool four_byte = false;
  const auto decoded =
      converter.Decode(encoding, Sample(bytes, encoding, &four_byte));
  if (!decoded.has_value()) {
    return 0.0;
  }
  size_t non_ascii = 0;
  size_t familiar = 0;
  size_t run = 0;
  size_t longest_run = 0;
  for (size_t pos = 0; pos < decoded->size();) {
    const char32_t scalar = ReadScalar(*decoded, &pos);
    const bool kana = encoding == SubtitleCharset::kShiftJis && IsKana(scalar);
    const bool han = scalar >= 0x4e00U && scalar <= 0x9fffU;
    if (scalar > 0x7fU) {
      ++non_ascii;
    }
    if (!kana && !han) {
      run = 0;
      continue;
    }
    ++run;
    longest_run = std::max(longest_run, run);
    if (kana || kCommonHan.find(scalar) != std::u32string_view::npos) {
      ++familiar;
    }
  }
  if (four_byte && familiar > 0U && longest_run >= 2U) {
    return 0.95;
  }
  if (longest_run < 2U || familiar < 2U || familiar * 5U < non_ascii) {
    return 0.0;
  }
  const double fraction =
      static_cast<double>(familiar) / static_cast<double>(non_ascii);
  return 0.5 + (0.4 * fraction);
}

}

std::optional<penumbra::SubtitleCharset> FindMultibyteEncoding(
    std::string_view canonical_name) {
  if (canonical_name == "shift-jis" || canonical_name == "sjis") {
    return SubtitleCharset::kShiftJis;
  }
  if (canonical_name == "gb18030") {
    return SubtitleCharset::kGb18030;
  }
  return std::nullopt;
}

std::string_view MultibyteEncodingName(SubtitleCharset encoding) {
  return encoding == SubtitleCharset::kShiftJis ? "shift_jis" : "gb18030";
}

std::optional<MultibyteDetection> DetectMultibyteEncoding(
    const SubtitleCharsetConverter& converter, std::string_view bytes,
    std::optional<SubtitleCharset> preferred) {
  const std::string_view::const_iterator first = std::ranges::find_if(
      bytes, [](char byte) { return static_cast<uint8_t>(byte) >= 0x80U; });
  const std::string_view probe(first, bytes.end());
  struct Candidate {
    SubtitleCharset encoding;
    double score;
  };
  std::array candidates = {
      Candidate{.encoding = SubtitleCharset::kShiftJis,
                .score = Score(converter, probe, SubtitleCharset::kShiftJis)},
      Candidate{.encoding = SubtitleCharset::kGb18030,
                .score = Score(converter, probe, SubtitleCharset::kGb18030)},
  };
  if (candidates[1].score > candidates[0].score) {
    std::swap(candidates[0], candidates[1]);
  }
  double confidence = candidates[0].score;
  if (candidates[1].score > 0.0) {
    const double margin = candidates[0].score - candidates[1].score;
    if (margin <= 0.05) {
      if (!preferred.has_value()) {
        return std::nullopt;
      }
      if (candidates[1].encoding == *preferred) {
        std::swap(candidates[0], candidates[1]);
      }
    }
    confidence = std::min(confidence, margin * 2.0);
  }
  for (const auto& candidate : candidates) {
    if (candidate.score == 0.0) {
      break;
    }
    auto decoded = converter.Decode(candidate.encoding, bytes);
    if (decoded.has_value()) {
      return MultibyteDetection{
          .utf8 = std::move(*decoded),
          .name = MultibyteEncodingName(candidate.encoding),
          .confidence = confidence};
    }
  }
  return std::nullopt;
}

}
