#include "umbra/player/single_byte_encoding.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace umbra::player::internal {
namespace {

constexpr uint8_t kClassMask = 7U;
constexpr uint8_t kScriptMask = 7U;
constexpr uint8_t kFinalFormFlag = 0x40U;
constexpr uint8_t kRareFlag = 0x80U;
constexpr unsigned kScriptShift = 3U;
constexpr uint8_t kLatinScript = 1U;
constexpr double kPreferredBonus = 2.5;
constexpr double kWindows1252Bonus = 0.25;
constexpr double kWindowsBonus = 0.1;
constexpr double kMinimumScorePerByte = 0.75;
constexpr double kMaximumConfidence = 0.95;
constexpr double kMarginForMaximumConfidence = 3.0;
constexpr double kUndefinedPenalty = 8.0;
constexpr double kInnerSymbolPenalty = 4.0;
constexpr double kEdgeSymbolPenalty = 1.0;
constexpr double kMidWordUppercasePenalty = 3.0;
constexpr double kMixedScriptPenalty = 3.0;
constexpr double kHighRunPenalty = 2.0;
constexpr double kMidWordFinalPenalty = 3.0;
constexpr double kWordFinalBonus = 1.0;
constexpr double kRareLetterPenalty = 1.0;
constexpr double kPunctuationBonus = 1.5;
constexpr double kIsolatedLetterScore = 0.5;

void AppendUtf8(uint32_t code_point, std::string* output) {
  if (code_point <= 0x7fU) {
    output->push_back(static_cast<char>(code_point));
  } else if (code_point <= 0x7ffU) {
    output->push_back(static_cast<char>(0xc0U | (code_point >> 6U)));
    output->push_back(static_cast<char>(0x80U | (code_point & 0x3fU)));
  } else {
    output->push_back(static_cast<char>(0xe0U | (code_point >> 12U)));
    output->push_back(static_cast<char>(0x80U | ((code_point >> 6U) & 0x3fU)));
    output->push_back(static_cast<char>(0x80U | (code_point & 0x3fU)));
  }
}

std::string NormaliseName(std::string_view name) {
  std::string normalised;
  normalised.reserve(name.size());
  for (const unsigned char character : name) {
    if (character != '-' && character != '_' && character != ' ') {
      normalised.push_back(static_cast<char>(std::tolower(character)));
    }
  }
  return normalised;
}

std::string_view LatinAlias(std::string_view normalised) {
  struct Alias {
    std::string_view name;
    std::string_view target;
  };
  static constexpr std::array<Alias, 14> kAliases = {{
      {.name = "latin1", .target = "iso-8859-1"},
      {.name = "latin2", .target = "iso-8859-2"},
      {.name = "latin3", .target = "iso-8859-3"},
      {.name = "latin4", .target = "iso-8859-4"},
      {.name = "latin5", .target = "iso-8859-9"},
      {.name = "latin6", .target = "iso-8859-10"},
      {.name = "latin7", .target = "iso-8859-13"},
      {.name = "latin8", .target = "iso-8859-14"},
      {.name = "latin9", .target = "iso-8859-15"},
      {.name = "latin10", .target = "iso-8859-16"},
      {.name = "tis620", .target = "iso-8859-11"},
      {.name = "cp874", .target = "windows-874"},
      {.name = "cyrillic", .target = "iso-8859-5"},
      {.name = "greek", .target = "iso-8859-7"},
  }};
  for (const Alias& alias : kAliases) {
    if (alias.name == normalised) {
      return alias.target;
    }
  }
  return {};
}

bool IsWindows(const SingleByteEncoding& encoding) {
  return encoding.name.starts_with("windows-");
}

struct ByteView {
  SingleByteClass kind = SingleByteClass::kSymbol;
  uint8_t script = 0;
  bool high = false;
  bool final_form = false;
  bool rare = false;
};

ByteView Classify(const SingleByteEncoding& encoding, uint8_t byte) {
  ByteView view;
  if (byte < 0x80U) {
    if (std::isalpha(byte) != 0) {
      view.kind = std::isupper(byte) != 0 ? SingleByteClass::kUppercase
                                          : SingleByteClass::kLowercase;
      view.script = kLatinScript;
    }
    return view;
  }
  const uint8_t packed = encoding.classes.at(byte - 0x80U);
  view.kind = static_cast<SingleByteClass>(packed & kClassMask);
  view.script = static_cast<uint8_t>((packed >> kScriptShift) & kScriptMask);
  view.high = true;
  view.final_form = (packed & kFinalFormFlag) != 0U;
  view.rare = (packed & kRareFlag) != 0U;
  return view;
}

bool IsLetter(const ByteView& view) {
  return view.kind == SingleByteClass::kLowercase ||
         view.kind == SingleByteClass::kUppercase ||
         view.kind == SingleByteClass::kCaseless;
}

struct Score {
  double total = 0.0;
  size_t evidence = 0;
};

double ScoreUppercase(const ByteView& previous, bool after) {
  if (previous.kind == SingleByteClass::kLowercase) {
    return -kMidWordUppercasePenalty;
  }
  if (previous.kind == SingleByteClass::kUppercase) {
    return 1.0;
  }
  return after ? 1.0 : 0.5;
}

double ScoreLetter(const ByteView& current, const ByteView& previous,
                   bool before, bool after) {
  if (current.rare) {
    return -kRareLetterPenalty;
  }
  if (current.kind == SingleByteClass::kUppercase) {
    return ScoreUppercase(previous, after);
  }
  return before || after ? 2.0 : kIsolatedLetterScore;
}

double ScoreKind(const ByteView& current, const ByteView& previous,
                 const ByteView& next) {
  const bool before = IsLetter(previous);
  const bool after = IsLetter(next);
  switch (current.kind) {
    case SingleByteClass::kUndefined:
      return -kUndefinedPenalty;
    case SingleByteClass::kSymbol:
      return before && after ? -kInnerSymbolPenalty : -kEdgeSymbolPenalty;
    case SingleByteClass::kPunctuation:
      return before != after ? kPunctuationBonus : 0.0;
    case SingleByteClass::kLowercase:
    case SingleByteClass::kUppercase:
    case SingleByteClass::kCaseless:
      return ScoreLetter(current, previous, before, after);
  }
  return 0.0;
}

double ScoreContext(const ByteView& current, const ByteView& previous,
                    const ByteView& next) {
  if (!IsLetter(current)) {
    return 0.0;
  }
  const bool after = IsLetter(next);
  double total = 0.0;
  if (current.final_form) {
    total += after ? -kMidWordFinalPenalty : kWordFinalBonus;
  }
  if (current.script == kLatinScript) {
    if (previous.high && next.high && IsLetter(previous) && after) {
      total -= kHighRunPenalty;
    }
  } else if (current.script != 0U) {
    const bool latin_before = !previous.high && IsLetter(previous);
    const bool latin_after = !next.high && after;
    if (latin_before || latin_after) {
      total -= kMixedScriptPenalty;
    }
  }
  return total;
}

Score ScoreEncoding(const SingleByteEncoding& encoding,
                    std::string_view bytes) {
  Score score;
  const size_t size = bytes.size();
  ByteView previous;
  ByteView current =
      size > 0U ? Classify(encoding, static_cast<uint8_t>(bytes[0])) : previous;
  for (size_t index = 0; index < size; ++index) {
    ByteView next;
    if (index + 1U < size) {
      next = Classify(encoding, static_cast<uint8_t>(bytes[index + 1U]));
    }
    if (current.high) {
      ++score.evidence;
      score.total += ScoreKind(current, previous, next) +
                     ScoreContext(current, previous, next);
    }
    previous = current;
    current = next;
  }
  return score;
}

}

std::string DecodeSingleByte(const SingleByteEncoding& encoding,
                             std::string_view bytes) {
  std::string output;
  output.reserve(bytes.size() * 2U);
  for (const char byte : bytes) {
    const auto value = static_cast<uint8_t>(byte);
    AppendUtf8(value < 0x80U ? value : encoding.code_points.at(value - 0x80U),
               &output);
  }
  return output;
}

const SingleByteEncoding* FindSingleByteEncoding(std::string_view name) {
  const std::string normalised = NormaliseName(name);
  const std::string_view alias = LatinAlias(normalised);
  for (const SingleByteEncoding& encoding : SingleByteEncodings()) {
    const std::string_view digits =
        encoding.name.substr(encoding.name.rfind('-') + 1U);
    const std::string short_form = IsWindows(encoding)
                                       ? "cp" + std::string(digits)
                                       : "iso8859" + std::string(digits);
    if (normalised == NormaliseName(encoding.name) ||
        normalised == short_form ||
        (!alias.empty() && alias == encoding.name)) {
      return &encoding;
    }
  }
  return nullptr;
}

SingleByteDetection DetectSingleByteEncoding(
    std::string_view bytes, const SingleByteEncoding* preferred) {
  const std::span<const SingleByteEncoding> encodings = SingleByteEncodings();
  std::vector<Score> scores;
  scores.reserve(encodings.size());
  size_t chosen = 0;
  double chosen_weighted = 0.0;
  for (size_t index = 0; index < encodings.size(); ++index) {
    const SingleByteEncoding& encoding = encodings[index];
    scores.push_back(ScoreEncoding(encoding, bytes));
    double weighted = scores.back().total;
    if (&encoding == preferred) {
      weighted += kPreferredBonus;
    }
    if (encoding.name == "windows-1252") {
      weighted += kWindows1252Bonus;
    }
    if (IsWindows(encoding)) {
      weighted += kWindowsBonus;
    }
    if (index == 0U || weighted > chosen_weighted) {
      chosen = index;
      chosen_weighted = weighted;
    }
  }
  SingleByteDetection detection;
  const size_t evidence = scores.empty() ? 0U : scores.front().evidence;
  if (evidence == 0U ||
      scores[chosen].total <
          kMinimumScorePerByte * static_cast<double>(evidence)) {
    return detection;
  }
  double best_other = scores[chosen == 0U ? 1U : 0U].total;
  for (size_t index = 0; index < scores.size(); ++index) {
    if (index != chosen) {
      best_other = std::max(best_other, scores[index].total);
    }
  }
  const double margin =
      (scores[chosen].total - best_other) / static_cast<double>(evidence);
  detection.encoding = &encodings[chosen];
  detection.confidence =
      std::clamp(margin * kMaximumConfidence / kMarginForMaximumConfidence, 0.0,
                 kMaximumConfidence);
  return detection;
}

}
