#include <woff2/decode.h>
#include <woff2/output.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "lux/desktop_ui/interface_fonts.h"
#include "umbra/base/json.h"
#include "umbra/theme/font_order.h"
#include "umbra/theme/font_sanitiser.h"

namespace lux::desktop_ui {
namespace {

using umbra::base::JsonValue;

template <typename T>
const T* Read(const JsonValue* value) {
  return value == nullptr ? nullptr : std::get_if<T>(&value->value);
}

using FaceRank = std::tuple<bool, int, int>;

std::optional<FaceRank> Rank(const JsonValue& face) {
  const auto* style = Read<std::string>(face.Find("style"));
  const auto* weight = Read<JsonValue::Array>(face.Find("weight"));
  if (style == nullptr || weight == nullptr || weight->size() != 2) {
    return std::nullopt;
  }
  const auto* low = Read<umbra::base::JsonNumber>(&weight->front());
  const auto* high = Read<umbra::base::JsonNumber>(&weight->back());
  const auto first = low != nullptr ? low->AsInt64() : std::nullopt;
  const auto last = high != nullptr ? high->AsInt64() : std::nullopt;
  if (!first || !last || *first < 1 || *last > 1000 || *first > *last) {
    return std::nullopt;
  }
  constexpr int kNormal = 400;
  constexpr int kMedium = 500;
  const int closest =
      std::clamp(kNormal, static_cast<int>(*first), static_cast<int>(*last));
  if (closest >= kNormal && closest <= kMedium) {
    return FaceRank{*style != "normal", 0, closest};
  }
  return FaceRank{*style != "normal", closest < kNormal ? 1 : 2,
                  closest < kNormal ? -closest : closest};
}

InterfaceFontBytes Decode(const std::string& encoded) {
  constexpr auto kMaxBytes = umbra::theme::kMaxFontUnpackedBytes;
  std::string decoded;
  if (encoded.size() > ((kMaxBytes + 2) / 3) * 4 ||
      !absl::Base64Unescape(encoded, &decoded) || decoded.empty() ||
      decoded.size() > kMaxBytes) {
    return nullptr;
  }
  if (!decoded.starts_with("wOF2")) {
    return std::make_shared<const std::vector<std::uint8_t>>(decoded.begin(),
                                                             decoded.end());
  }
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(decoded.data());
  const std::size_t size = woff2::ComputeWOFF2FinalSize(bytes, decoded.size());
  if (size == 0 || size > kMaxBytes) {
    return nullptr;
  }
  auto sfnt = std::make_shared<std::vector<std::uint8_t>>(size);
  woff2::WOFF2MemoryOut out(sfnt->data(), sfnt->size());
  if (!woff2::ConvertWOFF2ToTTF(bytes, decoded.size(), &out)) {
    return nullptr;
  }
  sfnt->resize(out.Size());
  return sfnt;
}

InterfaceFontBytes RegularFace(const JsonValue& family) {
  const auto* faces = Read<JsonValue::Array>(family.Find("faces"));
  std::optional<FaceRank> best;
  const std::string* data = nullptr;
  if (faces != nullptr) {
    for (const JsonValue& face : *faces) {
      const auto rank = Rank(face);
      const auto* bytes = Read<std::string>(face.Find("data"));
      if (bytes != nullptr && rank && (!best || *rank < *best)) {
        best = rank;
        data = bytes;
      }
    }
  }
  return data == nullptr ? nullptr : Decode(*data);
}

}

absl::StatusOr<ThemeFontStack> ReadThemeFontStack(
    std::string_view section, std::span<const std::string> families) {
  auto parsed = umbra::base::ParseJson(section, {});
  if (!parsed.ok()) {
    return parsed.status();
  }
  const JsonValue* projected = parsed->Find("fonts");
  ThemeFontStack stack;
  std::set<std::string> available;
  if (const auto* entries = Read<JsonValue::Object>(projected)) {
    for (const auto& family : *entries) {
      available.insert(family.key);
    }
  }
  for (const auto& choice :
       umbra::theme::ResolveFontOrder(families, available)) {
    if (choice.source == umbra::theme::FontSource::kInherited) {
      stack.push_back(nullptr);
    } else if (choice.source == umbra::theme::FontSource::kBundled) {
      if (auto face = RegularFace(*projected->Find(choice.key))) {
        stack.push_back(std::move(face));
      }
    }
  }
  if (families.empty()) {
    stack.push_back(nullptr);
  }
  return stack;
}

}
