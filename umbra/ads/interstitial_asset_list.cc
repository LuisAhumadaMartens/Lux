#include "umbra/ads/interstitial_asset_list.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/status/status.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "penumbra/interface/media_time.h"
#include "umbra/manifest/presentation.h"
#include "umbra/settings/settings_keys.h"
#include "umbra/settings/store.h"

namespace umbra::ads {
namespace {

constexpr int64_t kMaxDurationMicros = int64_t{7} * 24 * 3600 * 1'000'000;
constexpr int kMaxMantissaDigits = 18;
constexpr int64_t kMaxDecimalShift = 18;
constexpr std::string_view kHexDigits = "0123456789ABCDEF";

absl::Status Invalid(std::string_view detail) {
  return absl::InvalidArgumentError(absl::StrCat("asset list: ", detail));
}

bool IsDigit(char value) { return value >= '0' && value <= '9'; }

void AppendUtf8(uint32_t codepoint, std::string& out) {
  if (codepoint < 0x80) {
    out.push_back(static_cast<char>(codepoint));
  } else if (codepoint < 0x800) {
    out.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
    out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
  } else if (codepoint < 0x10000) {
    out.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
    out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
    out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
  } else {
    out.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
    out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
    out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
    out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
  }
}

int64_t Pow10(int64_t exponent) {
  int64_t result = 1;
  for (int64_t i = 0; i < exponent; ++i) {
    result *= 10;
  }
  return result;
}

std::optional<int64_t> DecimalToMicros(int64_t mantissa, int64_t exponent10) {
  const int64_t shift = exponent10 + 6;
  if (mantissa == 0) {
    return int64_t{0};
  }
  if (shift >= 0) {
    if (shift > kMaxDecimalShift) {
      return std::nullopt;
    }
    const int64_t scale = Pow10(shift);
    if (mantissa > std::numeric_limits<int64_t>::max() / scale) {
      return std::nullopt;
    }
    return mantissa * scale;
  }
  if (-shift > kMaxDecimalShift) {
    return int64_t{0};
  }
  const int64_t divisor = Pow10(-shift);
  return (mantissa / divisor) + ((mantissa % divisor) * 2 >= divisor ? 1 : 0);
}

struct Number {
  bool negative = false;
  int64_t micros = 0;
  bool in_range = true;
};

class Reader {
 public:
  explicit Reader(std::string_view input) : input_(input) {}

  void Space() {
    while (position_ < input_.size() &&
           (input_[position_] == ' ' || input_[position_] == '\n' ||
            input_[position_] == '\r' || input_[position_] == '\t')) {
      ++position_;
    }
  }

  [[nodiscard]] bool AtEnd() const { return position_ >= input_.size(); }

  [[nodiscard]] char Peek() const {
    return position_ < input_.size() ? input_[position_] : '\0';
  }

  bool Take(char value) {
    Space();
    if (position_ < input_.size() && input_[position_] == value) {
      ++position_;
      return true;
    }
    return false;
  }

  absl::StatusOr<std::string> String() {
    Space();
    if (position_ >= input_.size() || input_[position_] != '"') {
      return Invalid("expected a string");
    }
    ++position_;
    std::string result;
    while (position_ < input_.size()) {
      const char value = input_[position_++];
      if (value == '"') {
        return result;
      }
      if (value == '\\') {
        absl::Status status = Escape(result);
        if (!status.ok()) {
          return status;
        }
      } else if (static_cast<unsigned char>(value) < 0x20) {
        return Invalid("control character in a string");
      } else {
        result.push_back(value);
      }
    }
    return Invalid("unterminated string");
  }

  absl::StatusOr<Number> ReadNumber() {
    Space();
    Number number;
    if (Peek() == '-') {
      number.negative = true;
      ++position_;
    }
    if (!IsDigit(Peek())) {
      return Invalid("malformed number");
    }
    int64_t mantissa = 0;
    int digits = 0;
    int64_t exponent10 = 0;
    if (Peek() == '0') {
      ++position_;
    } else {
      while (IsDigit(Peek())) {
        Accumulate(Peek(), false, mantissa, digits, exponent10);
        ++position_;
      }
    }
    if (Peek() == '.') {
      ++position_;
      if (!IsDigit(Peek())) {
        return Invalid("malformed number");
      }
      while (IsDigit(Peek())) {
        Accumulate(Peek(), true, mantissa, digits, exponent10);
        ++position_;
      }
    }
    if (Peek() == 'e' || Peek() == 'E') {
      ++position_;
      bool negative_exponent = false;
      if (Peek() == '+' || Peek() == '-') {
        negative_exponent = Peek() == '-';
        ++position_;
      }
      if (!IsDigit(Peek())) {
        return Invalid("malformed number");
      }
      int64_t exponent = 0;
      while (IsDigit(Peek())) {
        if (exponent < 100000) {
          exponent = (exponent * 10) + (Peek() - '0');
        }
        ++position_;
      }
      exponent10 += negative_exponent ? -exponent : exponent;
    }
    const std::optional<int64_t> micros = DecimalToMicros(mantissa, exponent10);
    number.in_range = micros.has_value();
    number.micros = micros.value_or(0);
    return number;
  }

  absl::Status SkipValue(int depth) {
    if (depth > kMaxAssetListDepth) {
      return Invalid("nesting is too deep");
    }
    Space();
    const char first = Peek();
    if (first == '"') {
      return String().status();
    }
    if (first == '{') {
      return SkipObject(depth);
    }
    if (first == '[') {
      return SkipArray(depth);
    }
    if (first == '-' || IsDigit(first)) {
      return ReadNumber().status();
    }
    for (const std::string_view literal : {"true", "false", "null"}) {
      if (input_.substr(position_, literal.size()) == literal) {
        position_ += literal.size();
        return absl::OkStatus();
      }
    }
    return Invalid("unexpected value");
  }

  template <typename Member>
  absl::Status ForEachMember(const Member& on_member) {
    if (!Take('{')) {
      return Invalid("expected an object");
    }
    if (Take('}')) {
      return absl::OkStatus();
    }
    while (true) {
      absl::StatusOr<std::string> key = String();
      if (!key.ok()) {
        return key.status();
      }
      if (!Take(':')) {
        return Invalid("expected a colon");
      }
      absl::Status status = on_member(*key);
      if (!status.ok()) {
        return status;
      }
      if (Take('}')) {
        return absl::OkStatus();
      }
      if (!Take(',')) {
        return Invalid("expected a comma or the end of an object");
      }
    }
  }

  template <typename Element>
  absl::Status ForEachElement(const Element& on_element) {
    if (!Take('[')) {
      return Invalid("expected an array");
    }
    if (Take(']')) {
      return absl::OkStatus();
    }
    while (true) {
      absl::Status status = on_element();
      if (!status.ok()) {
        return status;
      }
      if (Take(']')) {
        return absl::OkStatus();
      }
      if (!Take(',')) {
        return Invalid("expected a comma or the end of an array");
      }
    }
  }

 private:
  static void Accumulate(char digit, bool fraction, int64_t& mantissa,
                         int& digits, int64_t& exponent10) {
    if (mantissa == 0 && digit == '0') {
      if (fraction) {
        --exponent10;
      }
      return;
    }
    if (digits < kMaxMantissaDigits) {
      mantissa = (mantissa * 10) + (digit - '0');
      ++digits;
      if (fraction) {
        --exponent10;
      }
    } else if (!fraction) {
      ++exponent10;
    }
  }

  absl::Status SkipObject(int depth) {
    return ForEachMember(
        [this, depth](const std::string&) { return SkipValue(depth + 1); });
  }

  absl::Status SkipArray(int depth) {
    return ForEachElement([this, depth]() { return SkipValue(depth + 1); });
  }

  std::optional<uint32_t> CodeUnit() {
    if (position_ + 4 > input_.size()) {
      return std::nullopt;
    }
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i) {
      const char digit = input_[position_ + i];
      value <<= 4;
      if (IsDigit(digit)) {
        value |= static_cast<uint32_t>(digit - '0');
      } else if (digit >= 'a' && digit <= 'f') {
        value |= static_cast<uint32_t>(digit - 'a' + 10);
      } else if (digit >= 'A' && digit <= 'F') {
        value |= static_cast<uint32_t>(digit - 'A' + 10);
      } else {
        return std::nullopt;
      }
    }
    position_ += 4;
    return value;
  }

  absl::Status Escape(std::string& result) {
    if (position_ >= input_.size()) {
      return Invalid("unterminated escape");
    }
    const char escaped = input_[position_++];
    switch (escaped) {
      case '"':
      case '\\':
      case '/':
        result.push_back(escaped);
        return absl::OkStatus();
      case 'n':
        result.push_back('\n');
        return absl::OkStatus();
      case 'r':
        result.push_back('\r');
        return absl::OkStatus();
      case 't':
        result.push_back('\t');
        return absl::OkStatus();
      case 'b':
        result.push_back('\b');
        return absl::OkStatus();
      case 'f':
        result.push_back('\f');
        return absl::OkStatus();
      case 'u':
        return UnicodeEscape(result);
      default:
        return Invalid("unknown escape");
    }
  }

  absl::Status UnicodeEscape(std::string& result) {
    std::optional<uint32_t> value = CodeUnit();
    if (!value.has_value()) {
      return Invalid("malformed unicode escape");
    }
    uint32_t codepoint = *value;
    if (codepoint >= 0xd800 && codepoint <= 0xdbff) {
      if (input_.substr(position_, 2) != "\\u") {
        return Invalid("unpaired surrogate");
      }
      position_ += 2;
      const std::optional<uint32_t> low = CodeUnit();
      if (!low.has_value() || *low < 0xdc00 || *low > 0xdfff) {
        return Invalid("unpaired surrogate");
      }
      codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (*low - 0xdc00);
    } else if (codepoint >= 0xdc00 && codepoint <= 0xdfff) {
      return Invalid("unpaired surrogate");
    }
    AppendUtf8(codepoint, result);
    return absl::OkStatus();
  }

  std::string_view input_;
  size_t position_ = 0;
};

bool IsAbsoluteHttpUri(std::string_view uri) {
  auto starts_with = [uri](std::string_view prefix) {
    return uri.size() > prefix.size() &&
           std::ranges::equal(uri.substr(0, prefix.size()), prefix,
                              [](char a, char b) {
                                return (a >= 'A' && a <= 'Z' ? a + 32 : a) == b;
                              });
  };
  return starts_with("http://") || starts_with("https://");
}

absl::StatusOr<std::optional<penumbra::TimeDelta>> ReadDuration(
    Reader& reader) {
  reader.Space();
  const char first = reader.Peek();
  if (first != '-' && !IsDigit(first)) {
    absl::Status status = reader.SkipValue(0);
    if (!status.ok()) {
      return status;
    }
    return std::optional<penumbra::TimeDelta>();
  }
  absl::StatusOr<Number> number = reader.ReadNumber();
  if (!number.ok()) {
    return number.status();
  }
  if (number->negative && number->micros != 0) {
    return std::optional<penumbra::TimeDelta>();
  }
  if (!number->in_range || number->micros > kMaxDurationMicros) {
    return std::optional<penumbra::TimeDelta>();
  }
  return std::optional<penumbra::TimeDelta>(
      penumbra::TimeDelta::FromMicroseconds(number->micros));
}

absl::StatusOr<std::optional<std::string>> ReadOptionalString(Reader& reader) {
  reader.Space();
  if (reader.Peek() != '"') {
    absl::Status status = reader.SkipValue(2);
    if (!status.ok()) {
      return status;
    }
    return std::optional<std::string>();
  }
  absl::StatusOr<std::string> value = reader.String();
  if (!value.ok()) {
    return value.status();
  }
  return std::optional<std::string>(std::move(*value));
}

absl::Status ReadSkipControlMember(Reader& reader, const std::string& key,
                                   InterstitialSkipControl& control,
                                   std::vector<std::string>& warnings) {
  if (key == "OFFSET" || key == "DURATION") {
    absl::StatusOr<std::optional<penumbra::TimeDelta>> value =
        ReadDuration(reader);
    if (!value.ok()) {
      return value.status();
    }
    if (!value->has_value()) {
      warnings.push_back(
          absl::StrCat("SKIP-CONTROL ", key, " is not a valid time"));
    } else if (key == "OFFSET") {
      control.offset = *value;
    } else {
      control.duration = *value;
    }
    return absl::OkStatus();
  }
  if (key == "LABEL-ID") {
    absl::StatusOr<std::optional<std::string>> label =
        ReadOptionalString(reader);
    if (!label.ok()) {
      return label.status();
    }
    if (!label->has_value()) {
      warnings.emplace_back("SKIP-CONTROL LABEL-ID is not a string");
    } else {
      control.label_id = std::move(*label);
    }
    return absl::OkStatus();
  }
  return reader.SkipValue(2);
}

absl::StatusOr<InterstitialSkipControl> ReadSkipControl(
    Reader& reader, std::vector<std::string>& warnings) {
  InterstitialSkipControl control;
  absl::Status status = reader.ForEachMember([&](const std::string& key) {
    return ReadSkipControlMember(reader, key, control, warnings);
  });
  if (!status.ok()) {
    return status;
  }
  return control;
}

struct AssetEntry {
  std::optional<std::string> uri;
  std::optional<penumbra::TimeDelta> duration;
  bool bad_duration = false;
};

absl::StatusOr<AssetEntry> ReadAsset(Reader& reader) {
  AssetEntry entry;
  absl::Status status =
      reader.ForEachMember([&](const std::string& key) -> absl::Status {
        if (key == "URI") {
          absl::StatusOr<std::optional<std::string>> uri =
              ReadOptionalString(reader);
          if (!uri.ok()) {
            return uri.status();
          }
          entry.uri = std::move(*uri);
          return absl::OkStatus();
        }
        if (key == "DURATION") {
          absl::StatusOr<std::optional<penumbra::TimeDelta>> duration =
              ReadDuration(reader);
          if (!duration.ok()) {
            return duration.status();
          }
          entry.duration = *duration;
          entry.bad_duration = !duration->has_value();
          return absl::OkStatus();
        }
        return reader.SkipValue(2);
      });
  if (!status.ok()) {
    return status;
  }
  return entry;
}

void AddAsset(AssetEntry& entry, size_t index,
              const InterstitialAssetListOptions& options,
              InterstitialAssetList& list) {
  if (!entry.uri.has_value() || !IsAbsoluteHttpUri(*entry.uri)) {
    list.warnings.push_back(
        absl::StrCat("asset ", index, " has no absolute HTTP URI"));
  } else if (!entry.duration.has_value()) {
    list.warnings.push_back(absl::StrCat(
        "asset ", index,
        entry.bad_duration ? " has an invalid DURATION" : " has no DURATION"));
  } else if (list.assets.size() >= options.max_assets) {
    list.warnings.push_back(
        absl::StrCat("asset ", index, " exceeds the asset limit"));
  } else {
    list.assets.push_back(
        {.uri = std::move(*entry.uri), .duration = *entry.duration});
  }
}

absl::Status ReadAssetElement(Reader& reader, size_t index,
                              const InterstitialAssetListOptions& options,
                              InterstitialAssetList& list) {
  reader.Space();
  if (reader.Peek() != '{') {
    absl::Status status = reader.SkipValue(2);
    if (status.ok()) {
      list.warnings.push_back(
          absl::StrCat("asset ", index, " is not an object"));
    }
    return status;
  }
  absl::StatusOr<AssetEntry> entry = ReadAsset(reader);
  if (!entry.ok()) {
    return entry.status();
  }
  AddAsset(*entry, index, options, list);
  return absl::OkStatus();
}

absl::Status ReadAssets(Reader& reader,
                        const InterstitialAssetListOptions& options,
                        InterstitialAssetList& list) {
  size_t index = 0;
  return reader.ForEachElement(
      [&]() { return ReadAssetElement(reader, index++, options, list); });
}

struct ListState {
  bool have_assets = false;
  bool have_skip_control = false;
};

absl::Status ReadSkipControlValue(Reader& reader, ListState& state,
                                  InterstitialAssetList& list) {
  if (state.have_skip_control) {
    return Invalid("duplicate SKIP-CONTROL");
  }
  state.have_skip_control = true;
  reader.Space();
  if (reader.Peek() != '{') {
    absl::Status status = reader.SkipValue(1);
    if (status.ok()) {
      list.warnings.emplace_back("SKIP-CONTROL is not an object");
    }
    return status;
  }
  absl::StatusOr<InterstitialSkipControl> control =
      ReadSkipControl(reader, list.warnings);
  if (!control.ok()) {
    return control.status();
  }
  list.skip_control = std::move(*control);
  return absl::OkStatus();
}

absl::Status ReadListMember(Reader& reader, const std::string& key,
                            const InterstitialAssetListOptions& options,
                            ListState& state, InterstitialAssetList& list) {
  if (key == "ASSETS") {
    if (state.have_assets) {
      return Invalid("duplicate ASSETS");
    }
    state.have_assets = true;
    return ReadAssets(reader, options, list);
  }
  if (key == "SKIP-CONTROL") {
    return ReadSkipControlValue(reader, state, list);
  }
  return reader.SkipValue(1);
}

bool IsUnreserved(char value) {
  return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
         IsDigit(value) || value == '-' || value == '.' || value == '_' ||
         value == '~';
}

std::string PercentEncode(std::string_view value) {
  std::string encoded;
  for (const char character : value) {
    if (IsUnreserved(character)) {
      encoded.push_back(character);
    } else {
      const auto byte = static_cast<unsigned char>(character);
      encoded.push_back('%');
      encoded.push_back(kHexDigits[byte >> 4]);
      encoded.push_back(kHexDigits[byte & 0x0f]);
    }
  }
  return encoded;
}

std::string FormatSeconds(penumbra::TimeDelta value) {
  const int64_t millis =
      (std::max<int64_t>(value.InMicroseconds(), 0) + 500) / 1000;
  std::string text = absl::StrCat(millis / 1000);
  const int64_t fraction = millis % 1000;
  if (fraction != 0) {
    std::string digits = absl::StrCat(fraction + 1000).substr(1);
    while (digits.back() == '0') {
      digits.pop_back();
    }
    absl::StrAppend(&text, ".", digits);
  }
  return text;
}

bool HasQueryParameter(std::string_view query, std::string_view name) {
  while (!query.empty()) {
    const size_t end = query.find('&');
    const std::string_view pair = query.substr(0, end);
    if (pair.substr(0, pair.find('=')) == name) {
      return true;
    }
    if (end == std::string_view::npos) {
      break;
    }
    query.remove_prefix(end + 1);
  }
  return false;
}

}

penumbra::TimeDelta InterstitialAssetList::TotalDuration() const {
  int64_t total = 0;
  for (const InterstitialAsset& asset : assets) {
    total += asset.duration.InMicroseconds();
  }
  return penumbra::TimeDelta::FromMicroseconds(total);
}

InterstitialAssetListOptions InterstitialAssetListOptionsFrom(
    const settings::Store& settings) {
  InterstitialAssetListOptions options;
  options.timeout = penumbra::TimeDelta::FromMilliseconds(
      settings.Get(settings::kAdsInterstitialsAssetListTimeoutMs));
  return options;
}

absl::StatusOr<InterstitialAssetList> ParseInterstitialAssetList(
    std::string_view json, const InterstitialAssetListOptions& options) {
  if (json.size() > options.max_bytes) {
    return Invalid("document is too large");
  }
  if (json.starts_with("\xef\xbb\xbf")) {
    json.remove_prefix(3);
  }
  Reader reader(json);
  InterstitialAssetList list;
  ListState state;
  absl::Status status = reader.ForEachMember([&](const std::string& key) {
    return ReadListMember(reader, key, options, state, list);
  });
  if (!status.ok()) {
    return status;
  }
  reader.Space();
  if (!reader.AtEnd()) {
    return Invalid("trailing data after the document");
  }
  if (!state.have_assets) {
    return Invalid("no ASSETS array");
  }
  return list;
}

std::string AddInterstitialQuery(std::string_view uri,
                                 const InterstitialRequestContext& context) {
  std::string_view fragment;
  const size_t hash = uri.find('#');
  if (hash != std::string_view::npos) {
    fragment = uri.substr(hash);
    uri = uri.substr(0, hash);
  }
  std::string_view existing;
  const size_t question = uri.find('?');
  if (question != std::string_view::npos) {
    existing = uri.substr(question + 1);
  }
  std::string result(uri);
  bool has_query = question != std::string_view::npos;
  auto append = [&](std::string_view name, const std::string& value) {
    if (value.empty() || HasQueryParameter(existing, name)) {
      return;
    }
    if (!has_query) {
      result.push_back('?');
      has_query = true;
    } else if (result.back() != '?' && result.back() != '&') {
      result.push_back('&');
    }
    absl::StrAppend(&result, name, "=", value);
  };
  append("_HLS_interstitial_id", PercentEncode(context.interstitial_id));
  append("_HLS_primary_id", PercentEncode(context.primary_id));
  if (context.start_offset.has_value() && context.start_offset->is_finite()) {
    append("_HLS_start_offset", FormatSeconds(*context.start_offset));
  }
  result.append(fragment);
  return result;
}

InterstitialSkipControl ResolveSkipControl(
    const manifest::HlsInterstitial& interstitial,
    const std::optional<InterstitialSkipControl>& asset_list_override) {
  InterstitialSkipControl control{
      .offset = interstitial.skip_control_offset,
      .duration = interstitial.skip_control_duration,
      .label_id = interstitial.skip_control_label_id};
  if (asset_list_override.has_value()) {
    if (asset_list_override->offset.has_value()) {
      control.offset = asset_list_override->offset;
    }
    if (asset_list_override->duration.has_value()) {
      control.duration = asset_list_override->duration;
    }
    if (asset_list_override->label_id.has_value()) {
      control.label_id = asset_list_override->label_id;
    }
  }
  return control;
}

}
